// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SessionState.h"

namespace phazite
{
// An operation as its tickets share it: what it does, the step it is at and what it waits for there, the project it is for,
// and whether it has ended. It lives while a callback holds it.
struct SessionState::Operation
{
    Doing doing = Doing::opening;
    Waiting waiting = Waiting::nothing;
    int projectNumber = 0;
    int step = 0;
    bool ended = false;
};

bool SessionState::canWait (Doing doing, Waiting waiting) noexcept
{
    if (waiting == Waiting::nothing)
        return true;

    switch (doing)
    {
        case Doing::opening:
            return waiting == Waiting::answer || waiting == Waiting::work || waiting == Waiting::close;
        case Doing::saving:
            return waiting == Waiting::answer || waiting == Waiting::pluginStates || waiting == Waiting::work;
        case Doing::savingAs:
            return waiting == Waiting::answer || waiting == Waiting::work;
        case Doing::closing:
            return waiting == Waiting::pluginStates || waiting == Waiting::answer || waiting == Waiting::save || waiting == Waiting::work;
        case Doing::quitting:
            return waiting == Waiting::versions;
        case Doing::importing:
            return waiting == Waiting::pluginStates || waiting == Waiting::work || waiting == Waiting::close;
        case Doing::command:
            return waiting == Waiting::pluginStates;
    }

    return false;
}

//==============================================================================
bool SessionState::Ticket::isCurrent() const noexcept
{
    return operation != nullptr && ! operation->ended && operation->step == step;
}

bool SessionState::Ticket::isUnderWay() const noexcept
{
    return operation != nullptr && ! operation->ended;
}

SessionState::Doing SessionState::Ticket::getDoing() const noexcept
{
    return operation != nullptr ? operation->doing : Doing::opening;
}

SessionState::Waiting SessionState::Ticket::getWaiting() const noexcept
{
    return waiting;
}

int SessionState::Ticket::getProjectNumber() const noexcept
{
    return operation != nullptr ? operation->projectNumber : 0;
}

SessionState::Watch::Watch (const Ticket& ticket)
    : operation (ticket.operation),
      step (ticket.step),
      projectNumber (ticket.getProjectNumber())
{
}

bool SessionState::Watch::isCurrent() const noexcept
{
    const auto watched = operation.lock();
    return watched != nullptr && ! watched->ended && watched->step == step;
}

bool SessionState::Watch::isUnderWay() const noexcept
{
    const auto watched = operation.lock();
    return watched != nullptr && ! watched->ended;
}

int SessionState::Watch::getProjectNumber() const noexcept
{
    return projectNumber;
}

int SessionState::Watch::getProjectNumberNow() const noexcept
{
    const auto watched = operation.lock();
    return watched != nullptr && ! watched->ended ? watched->projectNumber : 0;
}

//==============================================================================
SessionState::Ticket SessionState::begin (Doing doing, int projectNumber)
{
    std::erase_if (operations, [] (const std::weak_ptr<Operation>& o) { return o.expired() || o.lock()->ended; });

    Ticket ticket;
    ticket.operation = std::make_shared<Operation>();
    ticket.operation->doing = doing;
    ticket.operation->projectNumber = projectNumber;
    operations.push_back (ticket.operation);
    return ticket;
}

SessionState::Ticket SessionState::move (const Ticket& from, Waiting waiting)
{
    // From its current step only: a callback that a later step left behind, or one of an operation that ended, takes none.
    jassert (from.isCurrent());
    jassert (canWait (from.getDoing(), waiting));

    if (! from.isCurrent())
        return {};

    auto ticket = from;
    ticket.step = ++ticket.operation->step;
    ticket.waiting = ticket.operation->waiting = waiting;
    return ticket;
}

SessionState::Ticket SessionState::moveToProject (const Ticket& from, int projectNumber)
{
    // A close, from the step after its wait for the plug-ins' states, its project gone meanwhile.
    jassert (from.getDoing() == Doing::closing && from.getWaiting() == Waiting::nothing);

    auto ticket = move (from, Waiting::nothing);

    if (ticket.operation != nullptr)
        ticket.operation->projectNumber = projectNumber;

    return ticket;
}

void SessionState::end (const Ticket& ticket)
{
    jassert (ticket.isCurrent());

    if (ticket.operation != nullptr)
        ticket.operation->ended = true;
}

bool SessionState::endIfCurrent (const Ticket& ticket)
{
    if (! ticket.isCurrent())
        return false;

    end (ticket);
    return true;
}

//==============================================================================
template <typename Visit>
void SessionState::forEachUnderWay (Visit&& visit) const
{
    for (const auto& o : operations)
        if (const auto operation = o.lock(); operation != nullptr && ! operation->ended)
            visit (*operation);
}

bool SessionState::isIdle() const
{
    auto idle = true;
    forEachUnderWay ([&idle] (const Operation&) { idle = false; });
    return idle;
}

bool SessionState::isDoing (Doing doing) const
{
    auto found = false;
    forEachUnderWay ([&found, doing] (const Operation& o) { found = found || o.doing == doing; });
    return found;
}

bool SessionState::isDoing (Doing doing, Waiting waiting) const
{
    auto found = false;
    forEachUnderWay ([&found, doing, waiting] (const Operation& o) { found = found || (o.doing == doing && o.waiting == waiting); });
    return found;
}

juce::String SessionState::describe() const
{
    juce::StringArray said;
    forEachUnderWay ([&said] (const Operation& o) { said.add (getName (o.doing) + " (" + getName (o.waiting) + ")"); });
    return said.isEmpty() ? juce::String ("idle") : said.joinIntoString (", ");
}

juce::String SessionState::getName (Doing doing)
{
    switch (doing)
    {
        case Doing::opening:
            return "opening";
        case Doing::saving:
            return "saving";
        case Doing::savingAs:
            return "savingAs";
        case Doing::closing:
            return "closing";
        case Doing::quitting:
            return "quitting";
        case Doing::importing:
            return "importing";
        case Doing::command:
            return "command";
    }

    return {};
}

juce::String SessionState::getName (Waiting waiting)
{
    switch (waiting)
    {
        case Waiting::nothing:
            return "nothing";
        case Waiting::answer:
            return "answer";
        case Waiting::pluginStates:
            return "pluginStates";
        case Waiting::work:
            return "work";
        case Waiting::versions:
            return "versions";
        case Waiting::save:
            return "save";
        case Waiting::close:
            return "close";
    }

    return {};
}
} // namespace phazite
