// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Guide.h"
#include "ui/input/CommandUI.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    // A step's name, as the settings keep it.
    const char* getName (Guide::Step step)
    {
        switch (step)
        {
            case Guide::Step::play:
                return "play";
            case Guide::Step::playNotes:
                return "playNotes";
            case Guide::Step::addSound:
                return "addSound";
            case Guide::Step::record:
                return "record";
            case Guide::Step::exportSong:
                return "export";
        }

        return "";
    }

    // "press Space", or without a key, the other way to do it.
    juce::String pressOr (const CommandBridge& commands, const juce::String& commandID, const juce::String& otherwise)
    {
        const auto key = getKeyText (commands, commandID);
        return key.isNotEmpty() ? "press " + key : otherwise;
    }

    bool isComputerKeyboardOff (const CommandBridge& commands)
    {
        const auto* command = commands.getRegistry().find ("input.computerKeyboard");
        return command != nullptr && command->isTicked != nullptr && ! command->isTicked();
    }
} // namespace

Guide::Guide (CommandBridge& bridge, Settings& s, const ComputerKeyboard& computerKeyboard)
    : commands (bridge),
      settings (s),
      keyboard (computerKeyboard),
      done (s.get (Settings::guideStepsDone))
{
    commands.getRegistry().addListener (this);
}

Guide::~Guide()
{
    commands.getRegistry().removeListener (this);
}

bool Guide::isDone (Step step) const
{
    return done.contains (getName (step));
}

std::optional<Guide::Step> Guide::getNextStep() const
{
    for (int i = 0; i < numSteps; ++i)
        if (! isDone ((Step) i))
            return (Step) i;

    return {};
}

void Guide::markDone (Step step)
{
    if (isDone (step))
        return;

    done.add (getName (step));
    settings.set (Settings::guideStepsDone, done);
}

void Guide::commandInvoked (const Command& command)
{
    const auto& id = command.id;

    if (id == "transport.playStop" || id == "transport.playPause")
    {
        markDone (Step::play);
    }
    else if (id == "device.add" || id.startsWith ("help.example."))
    {
        markDone (Step::addSound); // the plug-in picker's instrument, or a song to play with
    }
    else if (id == "transport.record" || id == "transport.capture")
    {
        markDone (Step::playNotes); // recording what was played: playing came first, on whatever keyboard
        markDone (Step::record);
    }
    else if (id == "project.export")
    {
        markDone (Step::exportSong);
    }
}

juce::String Guide::getHint() const
{
    const auto next = getNextStep();

    if (! isOn() || ! next.has_value())
        return {};

    switch (*next)
    {
        case Step::play:
        {
            const auto key = getKeyText (commands, "transport.playStop");
            return "Try this: "
                   + (key.isNotEmpty() ? "press " + key + " to play the song, and " + key + " again to stop it."
                                       : juce::String ("click the play button at the top left to play the song."));
        }

        case Step::playNotes:
        {
            // The keys as the layout in use types them at their places (KeyboardLayout.h).
            const auto whiteKeys = keyboard.getWhiteKeysText();

            if (isComputerKeyboardOff (commands))
                return "Try this: " + pressOr (commands, "input.computerKeyboard", "click the keyboard button at the top")
                       + " to play notes on your computer keyboard, then " + whiteKeys + " on a track with an instrument.";

            return "Try this: select a track with an instrument and play it on your computer keyboard: " + whiteKeys
                   + " are the white keys, " + keyboard.getBlackKeysText() + " the black ones.";
        }

        case Step::addSound:
            return "Try this: drag an instrument or a sound from the browser on the left into the playlist, or open an example song "
                   "from Help > Example Songs to hear what Phazite does.";

        case Step::record:
        {
            auto text = "Try this: " + pressOr (commands, "transport.record", "click the red record button")
                        + " to record what you play onto the selected track, and again to stop.";

            if (const auto capture = getKeyText (commands, "transport.capture"); capture.isNotEmpty())
                text << " Played something good without recording? " << capture << " captures it.";

            return text;
        }

        case Step::exportSong:
            return "Try this: " + pressOr (commands, "project.export", "choose File > Export Song")
                   + " to export the song as a WAV file that plays anywhere.";
    }

    return {};
}

bool Guide::isOn() const
{
    return settings.get (Settings::guide);
}

void Guide::setOn (bool on)
{
    settings.set (Settings::guide, on);
}

void Guide::toggle()
{
    setOn (! isOn());
}

void Guide::addCommands (CommandRegistry& registry)
{
    registry.add ({ .id = "help.guide",
                    .name = words::commands::help::guide::name,
                    .category = categories::help,
                    .description = words::commands::help::guide::description,
                    .synonyms = phazite::splitSynonyms (words::commands::help::guide::synonyms),
                    .perform = [this] { toggle(); },
                    .isTicked = [this] { return isOn(); } });
}
} // namespace phazite::ui
