// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Lessons.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/chords/ChordModel.h"
#include "model/transport/RecordingModel.h"
#include "ui/input/CommandUI.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-shell.h>
#include <algorithm>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    // "press F7", or how to find a command that has no key.
    juce::String describeRun (const CommandBridge& commands, const juce::String& id)
    {
        namespace said = words::lessons::run;

        if (const auto key = getKeyText (commands, id); key.isNotEmpty())
            return said::press (key);

        const auto* command = commands.getRegistry().find (id);
        const auto name = command != nullptr ? command->name : id;
        const auto palette = getKeyText (commands, "view.commandPalette");
        return palette.isNotEmpty() ? said::search (name, palette) : said::searchWithoutKey (name);
    }

    // A step's text with its commands' keys, each sentence starting with a capital letter.
    juce::String fill (const CommandBridge& commands, juce::String text)
    {
        juce::String filled;
        static const juce::String run ("{run:"); // not user text: the mark of a command in a lesson's step, which keeps its ID

        while (text.contains (run))
        {
            filled << text.upToFirstOccurrenceOf (run, false, false);
            text = text.fromFirstOccurrenceOf (run, false, false);
            filled << describeRun (commands, text.upToFirstOccurrenceOf ("}", false, false));
            text = text.fromFirstOccurrenceOf ("}", false, false);
        }

        filled << text;
        juce::String capitalized;

        for (int i = 0; i < filled.length(); ++i)
        {
            const auto startsSentence = i == 0 || (i >= 2 && filled[i - 1] == ' ' && (filled[i - 2] == '.' || filled[i - 2] == '?'));
            capitalized << juce::String::charToString (startsSentence ? juce::CharacterFunctions::toUpperCase (filled[i]) : filled[i]);
        }

        return capitalized;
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
          words::lessons::beat::finished },

        { "recording", // not user text: the lesson's ID, the end of its command's ID
          words::lessons::recording::name,
          words::lessons::recording::description,
          { { .text = words::lessons::recording::steps::first, .doneBy = { "track.add" } },
            { .text = words::lessons::recording::steps::second,
              .doneBy = { "track.arm" },
              .isDone = [] (const ProjectContext& project) { return ! getArmedTracks (project).empty(); },
              .target = "track.arm" },
            { .text = words::lessons::recording::steps::third, .doneBy = { "transport.record" } },
            { .text = words::lessons::recording::steps::fourth, .doneBy = { "transport.punch" }, .target = "transport.record" } },
          words::lessons::recording::finished },

        { "arranging", // not user text: the lesson's ID, the end of its command's ID
          words::lessons::arranging::name,
          words::lessons::arranging::description,
          { { .text = words::lessons::arranging::steps::first, .doneBy = { "section.outline.*", "section.add" }, .target = "view.menus" },
            { .text = words::lessons::arranging::steps::second,
              .doneBy = { "edit.duplicate", "edit.duplicateAsAlias" },
              .target = "sections" },
            { .text = words::lessons::arranging::steps::third, .doneBy = { "transport.playStop", "transport.playPause" } },
            { .text = words::lessons::arranging::steps::fourth, .doneBy = { "project.export" }, .target = "view.menus" } },
          words::lessons::arranging::finished },

        { "effects", // not user text: the lesson's ID, the end of its command's ID
          words::lessons::effects::name,
          words::lessons::effects::description,
          { { .text = words::lessons::effects::steps::first, .doneBy = { "view.mixer" } },
            { .text = words::lessons::effects::steps::second, .doneBy = { "device.add" }, .target = "mixer" },
            { .text = words::lessons::effects::steps::third, .doneBy = { "automation.automateLastTouched" }, .target = "view.devices" },
            { .text = words::lessons::effects::steps::fourth, .doneBy = { "transport.playStop", "transport.playPause" } } },
          words::lessons::effects::finished },

        { "chords", // not user text: the lesson's ID, the end of its command's ID
          words::lessons::chords::name,
          words::lessons::chords::description,
          { { .text = words::lessons::chords::steps::first,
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
        return lesson->finished;

    return fill (commands, lesson->steps[(size_t) step].text);
}

juce::String Lessons::getHint() const
{
    if (lesson == nullptr)
        return {};

    if (isFinished())
        return words::lessons::hint::done (lesson->name, lesson->finished);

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
