// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Guide.h"
#include "ui/input/CommandUI.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-input.h>
#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace menuWords = ::phazite::text::ui::input;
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
        return key.isNotEmpty() ? juce::String (words::shared::press (key)) : otherwise;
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
            return key.isNotEmpty() ? juce::String (words::guide::tries::play (key)) : juce::String (words::guide::tries::playWithoutKey);
        }

        case Step::playNotes:
        {
            // The keys as the layout in use types them at their places (KeyboardLayout.h).
            const auto whiteKeys = keyboard.getWhiteKeysText();

            if (isComputerKeyboardOff (commands))
                return words::guide::tries::turnOnKeyboard (pressOr (commands, "input.computerKeyboard", words::guide::otherwise::keyboard),
                                                            whiteKeys);

            return words::guide::tries::playNotes (whiteKeys, keyboard.getBlackKeysText());
        }

        case Step::addSound:
            return words::guide::tries::addSound (menuWords::menuPath (menuWords::menus::help, menuWords::submenus::exampleSongs));

        case Step::record:
        {
            const auto record = pressOr (commands, "transport.record", words::guide::otherwise::record);

            if (const auto capture = getKeyText (commands, "transport.capture"); capture.isNotEmpty())
                return words::guide::tries::recordOrCapture (record, capture);

            return words::guide::tries::record (record);
        }

        case Step::exportSong:
        {
            const auto where = menuWords::menuPath (menuWords::menus::file, getCommandName (commands, "project.export"));
            return words::guide::tries::exportSong (
                pressOr (commands, "project.export", juce::String (words::guide::otherwise::exportSong (where))));
        }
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
