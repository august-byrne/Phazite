// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite's usage numbers count (src/ui/shell/UsageWatch.h): each command that runs, and how long the parts of the window
// are used, as the pointer and the clock the tests give it say. When they are sent is in UsageNumbersTests.cpp; which part a
// component of the real window is in, in MainWindowTests.cpp.
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "ui/shell/UsageWatch.h"

#include <limits>

using phazite::UsageNumbers;
using phazite::test::dispatchPendingMessages;
using Part = phazite::UsageNumbers::Part;

namespace
{
// Someone at Phazite's window, who agreed to send how they use it.
struct User
{
    phazite::test::TemporaryFolder temp;
    phazite::Settings settings;
    UsageNumbers numbers { settings,
                           { .server = "https://share.example.com",
                             .folder = temp.folder,
                             .getTime = [] { return juce::Time (2026, 11, 30, 10, 0); },
                             .tryAgainAfter = std::numeric_limits<juce::uint32>::max() } };
    phazite::CommandRegistry registry;
    juce::Component playlist, mixer, menu;
    double time = 1000.0;     // in seconds
    bool isRepeating = false; // a key is held down
    phazite::ui::UsageWatch::Sight sight { .isInFront = true, .pointer = { 100, 100 }, .under = &playlist };
    phazite::ui::UsageWatch watch { numbers, registry,
                                    [this] (const juce::Component& component)
                                    {
                                        return &component == &playlist ? std::optional (Part::playlist)
                                               : &component == &mixer  ? std::optional (Part::mixer)
                                                                       : std::nullopt;
                                    },
                                    [this] { return isRepeating; } };

    explicit User (bool agreed = true)
    {
        for (const auto* id : { "edit.undo", "edit.nudgeLeft", "transport.play" })
            registry.add ({ .id = id, .name = id, .perform = [] {} });

        watch.see = [this] { return sight; };
        watch.getTime = [this] { return time; };

        if (agreed)
            answer (true);
    }

    void answer (bool agrees)
    {
        numbers.answer (agrees);
        dispatchPendingMessages(); // which the watch hears by
    }

    void look (double after = 1.0)
    {
        time += after;
        watch.lookNow();
    }

    void move (const juce::Component* to, double after = 1.0)
    {
        sight.pointer.x += 10;
        sight.under = to;
        look (after);
    }

    void run (const juce::String& id, double after = 1.0)
    {
        time += after;
        REQUIRE (registry.invoke (id));
    }

    // Today's, in whole minutes, as it would be sent; and how often each command ran.
    juce::String getMinutes() const { return getPart ("minutes"); }
    juce::String getCommands() const { return getPart ("commands"); }

    juce::String getPart (const juce::String& name) const
    {
        return numbers.getToday()
            .fromFirstOccurrenceOf ("\"" + name + "\": {", false, false)
            .upToFirstOccurrenceOf ("}", false, false)
            .removeCharacters ("\n\"")
            .trim()
            .replace (",    ", ", ");
    }
};
} // namespace

TEST_CASE ("Phazite's use is watched only while the user agrees to send it")
{
    User user (false);
    CHECK_FALSE (user.watch.isWatching());
    user.run ("edit.undo");
    user.answer (false);
    CHECK_FALSE (user.watch.isWatching());
    user.run ("edit.undo");

    user.answer (true);
    CHECK (user.watch.isWatching());
    CHECK (user.getCommands() == "");
    user.run ("edit.undo");
    user.run ("transport.play");
    CHECK (user.getCommands() == "edit.undo: 1, transport.play: 1");

    user.answer (false);
    CHECK_FALSE (user.watch.isWatching());
    user.run ("edit.undo");
    CHECK (user.getCommands() == "");

    user.answer (true);
    user.run ("edit.undo");
    CHECK (user.getCommands() == "edit.undo: 1");

    // And from the start, in a later run of Phazite.
    phazite::ui::UsageWatch next { user.numbers, user.registry, [] (const juce::Component&) { return std::nullopt; },
                                   [] { return false; } };
    CHECK (next.isWatching());
}

TEST_CASE ("A part of the window is used while the pointer moves over it, presses in it, or commands run")
{
    User user;
    user.look(); // where the pointer is as it begins

    SUBCASE ("Moves")
    {
        for (int second = 0; second <= 120; ++second)
            user.move (&user.playlist);

        for (int second = 0; second < 60; ++second)
            user.move (&user.mixer);

        CHECK (user.getMinutes() == "playlist: 2, mixer: 1");
    }

    SUBCASE ("The time until the pointer gets to another part is the one's it leaves")
    {
        user.move (&user.playlist);
        user.move (&user.mixer, 50.0);
        CHECK (user.getMinutes() == "playlist: 1");
    }

    SUBCASE ("A press held still, as on a knob that hides the pointer")
    {
        user.move (&user.mixer);
        user.sight.isPressed = true;

        for (int second = 0; second < 60; ++second)
            user.look();

        CHECK (user.getMinutes() == "mixer: 1");
    }

    SUBCASE ("Commands from the keyboard, with the pointer still")
    {
        user.move (&user.playlist);

        for (int i = 0; i < 6; ++i)
        {
            user.run ("edit.undo", 9.0);
            user.look();
        }

        CHECK (user.getMinutes() == "playlist: 1");
    }

    SUBCASE ("Commands from the keyboard, with the pointer beside the window: the part used last")
    {
        user.move (&user.mixer);
        user.sight.under = nullptr;

        for (int i = 0; i < 6; ++i)
        {
            user.run ("edit.undo", 9.0);
            user.look();
        }

        CHECK (user.getMinutes() == "mixer: 1");
    }

    SUBCASE ("A menu over a part is that part's")
    {
        user.move (&user.mixer);

        for (int second = 0; second < 60; ++second)
            user.move (&user.menu);

        CHECK (user.getMinutes() == "mixer: 1");
    }
}

TEST_CASE ("What isn't use of Phazite isn't counted")
{
    User user;
    user.look();
    user.move (&user.playlist);

    SUBCASE ("The pointer rests: a song plays, or no one is there")
    {
        for (int second = 0; second < 600; ++second)
            user.look();

        user.move (&user.playlist);
        CHECK (user.getMinutes() == "");
    }

    SUBCASE ("Nothing comes after a command")
    {
        user.run ("transport.play");

        for (int second = 0; second < 600; ++second)
            user.look();

        CHECK (user.getMinutes() == "");
    }

    SUBCASE ("A pause of less than a minute, as one listens or thinks, counts; one of a minute doesn't")
    {
        user.move (&user.playlist, 59.0);
        CHECK (user.getMinutes() == "playlist: 1");
        user.move (&user.playlist, 60.0);
        CHECK (user.getMinutes() == "playlist: 1");
        user.move (&user.playlist, 59.0);
        CHECK (user.getMinutes() == "playlist: 2");
    }

    SUBCASE ("Another program is in front, though the pointer crosses Phazite's window")
    {
        user.sight.isInFront = false;

        for (int second = 0; second < 50; ++second)
            user.move (&user.playlist);

        user.sight.isInFront = true;
        user.move (&user.playlist);
        CHECK (user.getMinutes() == "");
    }

    SUBCASE ("The pointer moves beside Phazite's windows")
    {
        for (int second = 0; second < 50; ++second)
            user.move (nullptr);

        CHECK (user.getMinutes() == "");
    }

    SUBCASE ("The time while the numbers were off")
    {
        user.answer (false);
        user.answer (true);
        user.move (&user.playlist); // which may have been while they were off
        user.move (&user.playlist, 50.0);
        CHECK (user.getMinutes() == "");
    }
}

TEST_CASE ("A key held down, which runs its command over and over, is one use of it")
{
    User user;
    user.look();
    user.move (&user.playlist);
    user.run ("edit.nudgeLeft");

    // A keyboard begins to repeat a key after up to a second. The part it is held in is used meanwhile.
    user.isRepeating = true;

    for (int second = 0; second < 60; ++second)
    {
        user.run ("edit.nudgeLeft", 0.5);
        user.look (0.5);
    }

    CHECK (user.getCommands() == "edit.nudgeLeft: 1");
    CHECK (user.getMinutes() == "playlist: 1");

    // Pressed again and again, however fast, it is one each time.
    user.isRepeating = false;

    for (int i = 0; i < 5; ++i)
        user.run ("edit.nudgeLeft", 0.03);

    CHECK (user.getCommands() == "edit.nudgeLeft: 6");
}
