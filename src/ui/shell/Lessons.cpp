// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Lessons.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/chords/ChordModel.h"
#include "player/transport/RecordingModel.h"
#include "ui/input/CommandUI.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-input.h>
#include <PhaziteText/ui-shell.h>
#include <algorithm>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace menuWords = ::phazite::text::ui::input;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    // A command's name, or its ID where the registry has no such command (a test's own).
    juce::String nameCommand (const CommandBridge& commands, const juce::String& id)
    {
        const auto name = getCommandName (commands, id);
        return name.isNotEmpty() ? name : id;
    }

    // "press F7", or how to find a command that has no key: inside a sentence, or at its start, each its own text.
    juce::String describeRun (const CommandBridge& commands, const juce::String& id, bool startsSentence)
    {
        namespace said = words::lessons::run;

        if (const auto key = getKeyText (commands, id); key.isNotEmpty())
            return startsSentence ? juce::String (words::shared::pressFirst (key)) : juce::String (words::shared::press (key));

        const auto name = nameCommand (commands, id);
        const auto palette = getKeyText (commands, "view.commandPalette");

        if (palette.isNotEmpty())
            return startsSentence ? juce::String (said::searchFirst (name, palette)) : juce::String (said::search (name, palette));

        return startsSentence ? juce::String (said::searchWithoutKeyFirst (name)) : juce::String (said::searchWithoutKey (name));
    }

    // A step's text with its commands' keys and the places in the menus it names. The marks keep a command's ID, which no
    // part of a sentence can say: {run:id} inside a sentence, {Run:id} at its start.
    juce::String fill (const CommandBridge& commands, ::phazite::text::Text step)
    {
        const auto outlines = menuWords::menuPath (menuWords::menus::add, menuWords::submenus::songOutline);
        const auto lessonsMenu = menuWords::menuPath (menuWords::menus::help, menuWords::submenus::lessons);
        const auto examples = menuWords::menuPath (menuWords::menus::help, menuWords::submenus::exampleSongs);
        const auto progressions = nameCommand (commands, "chords.progressions");
        const auto punch = nameCommand (commands, "transport.punch");
        juce::String text (::phazite::text::fill (step, { { "outlines", outlines },
                                                          { "lessonsMenu", lessonsMenu },
                                                          { "examples", examples },
                                                          { "progressions", progressions },
                                                          { "punch", punch } }));
        juce::String filled;

        for (;;)
        {
            const auto inside = text.indexOf ("{run:"); // not user text: the marks of a command in a lesson's step
            const auto first = text.indexOf ("{Run:");  // not user text: the same at a sentence's start
            const auto at = inside < 0 ? first : (first < 0 ? inside : std::min (inside, first));

            if (at < 0)
                break;

            const auto end = text.indexOfChar (at, '}');

            if (end < 0)
                break;

            filled << text.substring (0, at) << describeRun (commands, text.substring (at + 5, end), at == first);
            text = text.substring (end + 1);
        }

        return filled + text;
    }

    bool matches (const juce::String& pattern, const juce::String& id)
    {
        return pattern.endsWithChar ('*') ? id.startsWith (pattern.dropLastCharacters (1)) : id == pattern;
    }

    // A track that plays notes through an instrument, which a beat needs first.
    bool hasInstrument (const ProjectContext& project)
    {
        const auto rows = getPlaylistRows (project);
        return std::any_of (rows.begin(), rows.end(), [] (const TrackRow& row) { return row.hasInstrument; });
    }
} // namespace

const std::vector<Lessons::Lesson>& Lessons::getAll()
{
    // Each starts from an empty project, as a new one is (the owner, 2026-11-01), and points at the control of each step.
    static const std::vector<Lesson> lessons {
        { "beat", // not user text: the lesson's ID, the end of its command's ID
          words::lessons::beat::name,
          words::lessons::beat::description,
          { { .text = words::lessons::beat::steps::first, .isDone = hasInstrument, .target = "view.commandPalette" },
            // Done while the piano roll shows: as F7 hides the lower panel when it shows the piano roll already (FL Studio's
            // F7), pressing it then would hide what the next step asks for.
            { .text = words::lessons::beat::steps::second, .target = "view.pianoRoll", .doneWhenShown = "pianoRoll" },
            { .text = words::lessons::beat::steps::third, .target = "pianoRoll" },
            { .text = words::lessons::beat::steps::fourth, .doneBy = { "transport.playStop", "transport.playPause" } },
            { .text = words::lessons::beat::steps::fifth, .doneBy = { "edit.duplicate", "edit.duplicateAsAlias" }, .target = "playlist" } },
          words::lessons::beat::finished_text },

        { "recording", // not user text: the lesson's ID, the end of its command's ID
          words::lessons::recording::name,
          words::lessons::recording::description,
          { { .text = words::lessons::recording::steps::first, .doneBy = { "track.add" } },
            { .text = words::lessons::recording::steps::second,
              .doneBy = { "track.arm" },
              .isDone = [] (const ProjectContext& project) { return ! getArmedTracks (project).empty(); },
              .target = "track.arm" },
            { .text = words::lessons::recording::steps::third, .doneBy = { "transport.record" } },
            { .text = words::lessons::recording::steps::fourth_text, .doneBy = { "transport.punch" }, .target = "transport.record" } },
          words::lessons::recording::finished },

        { "arranging", // not user text: the lesson's ID, the end of its command's ID
          words::lessons::arranging::name,
          words::lessons::arranging::description,
          { { .text = words::lessons::arranging::steps::first_text,
              .doneBy = { "section.outline.*", "section.add" },
              .target = "view.menus" },
            { .text = words::lessons::arranging::steps::second,
              .doneBy = { "edit.duplicate", "edit.duplicateAsAlias" },
              .target = "sections" },
            { .text = words::lessons::arranging::steps::third, .doneBy = { "transport.playStop", "transport.playPause" } },
            { .text = words::lessons::arranging::steps::fourth, .doneBy = { "project.export" }, .target = "view.menus" } },
          words::lessons::arranging::finished },

        { "effects", // not user text: the lesson's ID, the end of its command's ID
          words::lessons::effects::name,
          words::lessons::effects::description,
          { { .text = words::lessons::effects::steps::first_text, .doneBy = { "view.mixer" } },
            { .text = words::lessons::effects::steps::second, .doneBy = { "device.add" }, .target = "mixer" },
            { .text = words::lessons::effects::steps::third, .doneBy = { "automation.automateLastTouched" }, .target = "view.devices" },
            { .text = words::lessons::effects::steps::fourth, .doneBy = { "transport.playStop", "transport.playPause" } } },
          words::lessons::effects::finished },

        { "chords", // not user text: the lesson's ID, the end of its command's ID
          words::lessons::chords::name,
          words::lessons::chords::description,
          { { .text = words::lessons::chords::steps::first_text,
              .isDone = [] (const ProjectContext& project) { return hasLaneChords (project); } },
            { .text = words::lessons::chords::steps::second, .target = "chordLane" },
            { .text = words::lessons::chords::steps::third, .target = "pianoRoll" },
            { .text = words::lessons::chords::steps::fourth, .doneBy = { "transport.playStop", "transport.playPause" } } },
          words::lessons::chords::finished },
    };

    return lessons;
}

Lessons::Lessons (CommandBridge& bridge, const ProjectContext& projectContext, Settings& s)
    : commands (bridge),
      context (projectContext),
      settings (s)
{
    commands.getRegistry().addListener (this);
}

Lessons::~Lessons()
{
    commands.getRegistry().removeListener (this);
}

void Lessons::start (const juce::String& id)
{
    for (const auto& each : getAll())
    {
        if (id == each.id)
        {
            lesson = &each;
            step = -1;
            setStep (0);
            update(); // a step done already is passed
            return;
        }
    }
}

void Lessons::stop()
{
    if (lesson == nullptr)
        return;

    lesson = nullptr;
    step = 0;

    if (onChange != nullptr)
        onChange();
}

juce::String Lessons::getRunningID() const
{
    return lesson != nullptr ? juce::String (lesson->id) : juce::String();
}

bool Lessons::isFinished() const noexcept
{
    return lesson != nullptr && step >= (int) lesson->steps.size();
}

juce::String Lessons::getText() const
{
    if (lesson == nullptr)
        return {};

    if (isFinished())
        return fill (commands, lesson->finished);

    return fill (commands, lesson->steps[(size_t) step].text);
}

juce::String Lessons::getHint() const
{
    if (lesson == nullptr)
        return {};

    if (isFinished())
        return words::lessons::hint::done (lesson->name, getText());

    return words::lessons::hint::step (lesson->name, step + 1, (int) lesson->steps.size(), getText());
}

juce::String Lessons::getTarget() const
{
    if (lesson == nullptr || isFinished())
        return {};

    const auto& current = lesson->steps[(size_t) step];

    if (current.target != nullptr)
        return current.target;

    // The control of the command that does it; not of a pattern ("section.outline.*").
    if (! current.doneBy.empty() && ! juce::String (current.doneBy.front()).endsWithChar ('*'))
        return current.doneBy.front();

    return {};
}

bool Lessons::waitsForNext() const
{
    if (lesson == nullptr || isFinished())
        return false;

    const auto& current = lesson->steps[(size_t) step];
    return current.doneBy.empty() && current.isDone == nullptr && current.doneWhenShown == nullptr;
}

bool Lessons::isStepDone (const Step& current) const
{
    return (current.isDone != nullptr && current.isDone (context))
           || (current.doneWhenShown != nullptr && isShown != nullptr && isShown (current.doneWhenShown));
}

void Lessons::next()
{
    if (lesson == nullptr)
        return;

    if (isFinished())
        stop();
    else
        setStep (step + 1);
}

void Lessons::back()
{
    if (lesson != nullptr && step > 0)
        setStep (step - 1);
}

void Lessons::setStep (int newStep)
{
    if (lesson == nullptr || newStep == step)
        return;

    step = juce::jlimit (0, (int) lesson->steps.size(), newStep);

    // Finished: kept as done, for Help > Lessons.
    if (isFinished() && ! isDone (lesson->id))
    {
        auto done = settings.get (Settings::lessonsDone);
        done.add (lesson->id);
        settings.set (Settings::lessonsDone, done);
    }

    if (onChange != nullptr)
        onChange();
}

void Lessons::update()
{
    while (lesson != nullptr && ! isFinished() && isStepDone (lesson->steps[(size_t) step]))
        setStep (step + 1);
}

bool Lessons::isDone (const juce::String& id) const
{
    return settings.get (Settings::lessonsDone).contains (id);
}

void Lessons::commandInvoked (const Command& command)
{
    if (lesson == nullptr || isFinished())
        return;

    for (const auto* pattern : lesson->steps[(size_t) step].doneBy)
    {
        if (matches (pattern, command.id))
        {
            setStep (step + 1);
            update();
            return;
        }
    }
}

void Lessons::addCommands (CommandRegistry& registry)
{
    for (const auto& each : getAll())
    {
        const juce::String id (each.id), lessonName (each.name), name (words::commands::help::lesson::name (lessonName));
        registry.add ({ .id = "help.lesson." + id,
                        .name = name,
                        .category = categories::help,
                        .description = each.description,
                        .synonyms = phazite::splitSynonyms (words::commands::help::lesson::synonyms),
                        .perform = [this, id] { start (id); },
                        .isTicked = [this, id] { return getRunningID() == id; },
                        .currentName = [this, id, lessonName]
                        { return isDone (id) ? juce::String (words::commands::help::lesson::done (lessonName)) : juce::String(); } });
    }

    registry.add ({ .id = "help.stopLesson",
                    .name = words::commands::help::stopLesson::name,
                    .category = categories::help,
                    .description = words::commands::help::stopLesson::description,
                    .synonyms = phazite::splitSynonyms (words::commands::help::stopLesson::synonyms),
                    .perform = [this] { stop(); },
                    .isEnabled = [this] { return isRunning(); } });
}
} // namespace phazite::ui
