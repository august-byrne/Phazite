// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's time signatures in the rulers (src/ui/timeline/RulerBars.h, TimeSignatureMenu.h; roadmap step S7.8): where the
// bars' numbers and the flags have room, and what is kept in view; a flag's click, menu, typed field and drag, with the mouse;
// a song that changes under them; and the piano roll's bars, grid and flags, which count from its clip's start. The song's own
// rules are TimeSignatureTests.cpp's.
#include "EditorScreens.h"
#include "SongCheck.h"
#include "UndoCheck.h"
#include "model/arrangement/TimelineModel.h"
#include "model/transport/TempoModel.h"
#include "model/transport/internal/Playback.h"
#include "model/transport/internal/Tempo.h"
#include "ui/components/TypedField.h"
#include "ui/playlist/SectionsStrip.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/timeline/RulerBars.h"

#include <cmath>
#include <initializer_list>
#include <optional>
#include <vector>

namespace phazite::test
{
namespace
{
    constexpr auto ctrl = juce::ModifierKeys::commandModifier;

    // What a ruler shows of some bars, a beat so many pixels wide, 600 pixels from a beat: its numbers and flags from left to
    // right, each where it starts, with "*" for what is kept in view and "|" for a tick without its number or a mark without its
    // flag. A digit is 7 pixels wide, and a flag 26.
    juce::String describe (const Bars& bars, double pixelsPerBeat, double from, bool hasFlags = true)
    {
        ui::TimelineView view;
        view.start = beatAt (from);
        view.pixelsPerBeat = pixelsPerBeat;
        const ui::RulerBars shown ({ .bars = bars,
                                     .origin = {},
                                     .view = view,
                                     .shown = { 0.0f, 600.0f },
                                     .columns = { -64, 601 },
                                     .hasFlags = hasFlags,
                                     .getNumberWidth = [] (int bar) { return 7.0f * (float) juce::String (bar + 1).length(); },
                                     .getFlagWidth = [] (TimeSignature) { return 26.0f; } });
        std::vector<std::pair<float, juce::String>> all;

        for (const auto& number : shown.getNumbers())
            all.emplace_back (number.hasRoom ? number.x : (float) number.column,
                              number.hasRoom ? juce::String (number.bar + 1) + (number.pinned ? "*" : "") : juce::String ("|"));

        for (const auto& flag : shown.getFlags())
        {
            const auto signature = bars.getTimeSignatures()[flag.index].signature;
            all.emplace_back (flag.x.isEmpty() ? (float) flag.column + 0.25f : flag.x.getStart(),
                              flag.x.isEmpty() ? juce::String ("|")
                                               : juce::String (signature.numerator) + "/" + juce::String (signature.denominator)
                                                     + (flag.pinned ? "*" : ""));
        }

        std::stable_sort (all.begin(), all.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
        juce::StringArray texts;

        for (const auto& [x, text] : all)
            if (x < 600.0f)
                texts.add (text + "@" + juce::String (juce::roundToInt (x)));

        return texts.joinIntoString (" ");
    }

    // A playlist from the song's start, a beat 12 pixels wide, with 3/4 from bar 9 (beat 32) and 4/4 again from bar 17 (beat
    // 56), and its ruler with the mouse on it.
    struct FlagScreen
    {
        FlagScreen()
        {
            setTimeSignatureChanges (screen.getSong(),
                                     { { beatAt (0.0), { 4, 4 } }, { beatAt (32.0), { 3, 4 } }, { beatAt (56.0), { 4, 4 } } });
            screen.getSong().getHistory().clear();
            screen.playlist.zoomTo ({ beatAt (0.0), beatAt (screen.lanes->getWidth() / 12.0) });
            deliverChanges();
            ruler = dynamic_cast<ui::TimelineRuler*> (findComponentWithTitle (screen.playlist, "Timeline"));
            REQUIRE (ruler != nullptr);
        }

        // The flags as they show: "4/4 3/4 4/4", with "*" for one that starts earlier, "|" for one without room.
        static juce::String describe (const std::vector<ui::TimelineRuler::Flag>& flags)
        {
            juce::StringArray texts;

            for (const auto& flag : flags)
                texts.add (flag.area.isEmpty() ? juce::String ("|")
                                               : juce::String (flag.change.signature.numerator) + "/"
                                                     + juce::String (flag.change.signature.denominator) + (flag.startsEarlier ? "*" : ""));

            return texts.joinIntoString (" ");
        }

        juce::String flags() const { return describe (ruler->getFlags()); }

        ui::TimelineRuler::Flag flagAt (double beat) const
        {
            for (const auto& flag : ruler->getFlags())
                if (std::abs (flag.change.beat.inBeats() - beat) < 1.0e-6)
                    return flag;

            FAIL ("no flag from beat " << beat);
            return {};
        }

        juce::Point<int> middleOf (double beat) const { return flagAt (beat).area.getCentre().toInt(); }
        juce::Point<int> below (double beat) const { return { screen.xOf (beat), ruler->getHeight() - 9 }; }

        // The song's time signatures, by the beat each starts at.
        juce::String song() const
        {
            juce::StringArray all;

            for (const auto& change : getTimeSignatureChanges (screen.context))
                all.add (juce::String (change.beat.inBeats()) + ":" + juce::String (change.signature.numerator) + "/"
                         + juce::String (change.signature.denominator));

            return all.joinIntoString (" ");
        }

        juce::Image paint() const
        {
            juce::Image image (juce::Image::ARGB, ruler->getWidth(), ruler->getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (image);
            ruler->paintEntireComponent (g, false);
            return image;
        }

        PlaylistScreen screen;
        ui::TimelineRuler* ruler = nullptr;
    };

    // Whether a menu offers an item, found as findMenuItem() finds it, that can be chosen.
    bool offers (const juce::PopupMenu& menu, const std::vector<juce::String>& path)
    {
        const auto* item = findMenuItem (menu, path);
        return item != nullptr && item->isEnabled;
    }

    // Closes the menu shown, as a click elsewhere does.
    void closeMenu()
    {
        juce::PopupMenu::dismissAllActiveMenus();
        dispatchPendingMessages();
    }
} // namespace

TEST_CASE ("A ruler shows every bar's number, or every so many, and keeps the one under its left edge in view")
{
    const Bars bars; // 4/4
    CHECK (describe (bars, 40.0, 0.0, false) == juce::String ("1@8 2@168 3@328 4@488"));
    CHECK (describe (bars, 6.0, 0.0, false).startsWith ("1@8 3@56 5@104 7@152")); // bars 24 pixels wide
    CHECK (describe (bars, 40.0, 1.0, false).startsWith ("1*@8 2@128"));

    // Pushed out by the next one as it comes.
    CHECK (describe (bars, 40.0, 3.75, false).startsWith ("1*@3 2@18"));
}

TEST_CASE ("A time signature's flag follows the number of the bar it starts, the numbers beside it giving way")
{
    const Bars bars ({ { beatAt (0.0), { 4, 4 } }, { beatAt (8.0), { 3, 4 } }, { beatAt (20.0), { 4, 4 } } });
    CHECK (describe (bars, 40.0, 0.0) == juce::String ("1@8 4/4@19 2@168 3@328 3/4@339 4@448 5@568"));

    // The bar a change starts has its number whatever the numbers count by; those of the bars beside it, whose tick or number
    // would touch a flag or cross the next time signature's bar line, have none: here every bar of 4/4, 40 pixels wide, and every
    // other of 3/4, 30 wide.
    CHECK (describe (bars, 10.0, 0.0)
           == juce::String ("1@8 4/4@19 3@88 3/4@99 5@148 7@208 4/4@219 9@288 10@328 11@368 12@408 13@448 14@488 15@528 16@568"));

    // Where the next change is near, the flag goes without its bar's number, and then leaves a mark.
    const Bars near ({ { beatAt (0.0), { 4, 4 } }, { beatAt (4.0), { 2, 4 } }, { beatAt (6.0), { 3, 4 } }, { beatAt (9.0), { 4, 4 } } });
    CHECK (describe (near, 25.0, 0.0).startsWith ("1@8 4/4@19 2@108 2/4@119 3@158 3/4@169 4@233 4/4@244"));
    CHECK (describe (near, 20.0, 0.0).startsWith ("1@8 4/4@19 |@80 2/4@88 3@128 3/4@139 4@188 4/4@199"));
    CHECK (describe (near, 12.0, 0.0).startsWith ("|@0 4/4@8 |@48 |@48 |@72 |@72 4@116 4/4@127"));
}

TEST_CASE ("The time signature in effect at a ruler's left edge stays there with its bar's number, until the next one pushes it out")
{
    const Bars bars ({ { beatAt (0.0), { 4, 4 } }, { beatAt (32.0), { 3, 4 } }, { beatAt (56.0), { 4, 4 } } });

    // In bar 10, and as the view goes on through the bars: the flag stays put, and the number changes in place, one that would run
    // into them gone.
    CHECK (describe (bars, 40.0, 36.0).startsWith ("10*@8 3/4*@26 11@88 12@208"));
    CHECK (describe (bars, 40.0, 37.5).startsWith ("10*@8 3/4*@26 12@148"));
    CHECK (describe (bars, 40.0, 38.0).startsWith ("11@8 3/4*@26 12@128") == false); // bar 11 starts at the edge: kept too, below
    CHECK (describe (bars, 40.0, 38.0).startsWith ("11*@8 3/4*@26 12@128"));

    // The next change comes: they leave with it, never under it.
    CHECK (describe (bars, 40.0, 54.5).startsWith ("16*@8 3/4*@26 17@68 4/4@86"));
    CHECK (describe (bars, 40.0, 55.0).startsWith ("16*@-8 3/4*@10 17@48 4/4@66"));
    CHECK (describe (bars, 40.0, 56.0).startsWith ("17@8 4/4@26 18@168"));
}

TEST_CASE ("The rulers show the song's time signatures while it has more than one, as they change and after an Undo")
{
    PlaylistScreen screen;
    auto& context = screen.context;
    screen.playlist.zoomTo ({ beatAt (0.0), beatAt (screen.lanes->getWidth() / 12.0) });
    auto* ruler = dynamic_cast<ui::TimelineRuler*> (findComponentWithTitle (screen.playlist, "Timeline"));
    REQUIRE (ruler != nullptr);
    CHECK (ruler->getFlags().empty());

    addTimeSignatureChange (context, beatAt (33.0), { 3, 4 });
    deliverChanges();
    CHECK (FlagScreen::describe (ruler->getFlags()) == juce::String ("4/4 3/4"));
    REQUIRE (ruler->getFlags().size() == 2);
    CHECK (ruler->getFlags()[1].bar == 8);
    CHECK (ruler->getFlags()[1].area.getX() > (float) screen.xOf (32.0));
    CHECK (ruler->getFlags()[1].area.getRight() < (float) screen.xOf (38.0));

    // Its chip in the ruler, over its ground.
    const auto& p = ui::getPalette (*ruler);
    juce::Image image (juce::Image::ARGB, ruler->getWidth(), ruler->getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics g (image);
        ruler->paintEntireComponent (g, false);
    }
    const auto area = ruler->getFlags()[1].area.toNearestInt();
    CHECK (image.getPixelAt (area.getX() + 2, area.getCentreY()) != p.surfaceRaised);

    phazite::undo (screen.getSong());
    deliverChanges();
    CHECK (ruler->getFlags().empty());
    phazite::redo (screen.getSong());
    deliverChanges();
    CHECK (FlagScreen::describe (ruler->getFlags()) == juce::String ("4/4 3/4"));

    // Another project's.
    const auto other = createSong();
    setSong (context, other.get());
    deliverChanges();
    CHECK (ruler->getFlags().empty());
    setSong (context, &screen.getSong());
}

TEST_CASE ("A click on a time signature's flag opens its menu, which changes it, completes the bar before it and deletes it")
{
    const ScopedDisplay display; // the menu needs one to open on
    FlagScreen s;
    auto& song = s.screen.getSong();
    UndoCheck undo (song);
    CHECK (s.flags() == juce::String ("4/4 3/4 4/4"));

    // A click, and a right-click, each open it; neither moves the playhead.
    Mouse mouse (*s.ruler);
    mouse.click (s.middleOf (32.0));
    CHECK (isMenuShown());
    closeMenu();
    mouse.click (s.middleOf (32.0), juce::ModifierKeys::rightButtonModifier);
    CHECK (isMenuShown());
    closeMenu();
    CHECK (getPlayStart (s.screen.context) == BeatPosition());
    CHECK (s.song() == juce::String ("0:4/4 32:3/4 56:4/4"));

    // What it offers.
    auto menu = s.ruler->getFlagMenu (s.flagAt (32.0));
    REQUIRE (findMenuItem (menu, { "3/4 from bar 9" }) != nullptr);
    CHECK (findMenuItem (menu, { "3/4 from bar 9" })->isSectionHeader);
    CHECK (findMenuItem (menu, { "3/4" })->isTicked);
    CHECK (offers (menu, { "6/8" }));
    CHECK (offers (menu, { "Other..." }));
    CHECK (offers (menu, { "Delete Time Signature Change" }));
    CHECK (offers (menu, { "Delete All Time Signature Changes" }));

    undo.check ("Change Time Signature", [&] { REQUIRE (runMenuItem (menu, { "7/8" })); });
    deliverChanges();
    CHECK (s.song() == juce::String ("0:4/4 32:7/8 56:4/4"));
    CHECK (s.flags() == juce::String ("4/4 7/8 4/4"));

    // The last bar of 7/8 now ends half a beat short, an eighth: completed, what comes after it is that much later.
    menu = s.ruler->getFlagMenu (s.flagAt (56.0));
    CHECK (findMenuItem (menu, { "4/4 from bar 16" }) != nullptr);
    undo.check ("Complete Bar", [&] { REQUIRE (runMenuItem (menu, { "Complete Bar 15 (Add 1 beat)" })); });
    deliverChanges();
    CHECK (s.song() == juce::String ("0:4/4 32:7/8 56.5:4/4"));
    menu = s.ruler->getFlagMenu (s.flagAt (56.5));

    for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
        CHECK_FALSE (item.getItem().text.startsWith ("Complete"));

    undo.check ("Delete Time Signature Change",
                [&] { REQUIRE (runMenuItem (s.ruler->getFlagMenu (s.flagAt (32.0)), { "Delete Time Signature Change" })); });
    deliverChanges();
    CHECK (s.song() == juce::String ("0:4/4 56.5:4/4")); // it starts a bar still, half a beat into one

    // The song's first can't go; the last change gone, the rulers show none.
    menu = s.ruler->getFlagMenu (s.flagAt (0.0));
    CHECK (findMenuItem (menu, { "Delete Time Signature Change" }) == nullptr);
    CHECK (offers (menu, { "Delete All Time Signature Changes" })); // a command's item
    undo.check ("Delete All Time Signature Changes", [&] { REQUIRE (s.screen.registry.invoke ("transport.removeTimeSignatureChanges")); });
    deliverChanges();
    CHECK (s.ruler->getFlags().empty());
    undo.walkBackAndForth();
    checkSong (song);
}

TEST_CASE ("Other... types a time signature over its flag; one Phazite doesn't take, and Escape, change nothing")
{
    FlagScreen s;
    const auto type = [&s] (const char* text, const juce::KeyPress& key)
    {
        REQUIRE (runMenuItem (s.ruler->getFlagMenu (s.flagAt (32.0)), { "Other..." }));
        auto* field = s.ruler->getTimeSignatureField().get();
        REQUIRE (field != nullptr);
        CHECK (field->isShowing());

        // Over the flag.
        const auto flag = s.screen.window.getLocalArea (s.ruler, s.flagAt (32.0).area.toNearestInt());
        CHECK (s.screen.window.getLocalArea (field, field->getLocalBounds()).contains (flag.getCentre()));
        field->setText (text, juce::dontSendNotification);
        field->keyPressed (key);
        deliverChanges();
        CHECK (s.ruler->getTimeSignatureField().get() == nullptr); // gone, a message later
    };

    const juce::KeyPress enter (juce::KeyPress::returnKey), escape (juce::KeyPress::escapeKey);
    type ("5/8", enter);
    CHECK (s.song() == juce::String ("0:4/4 32:5/8 56:4/4"));
    type ("7 8", enter);
    CHECK (s.song() == juce::String ("0:4/4 32:7/8 56:4/4"));

    // One the menu doesn't list comes first in it from then on, ticked.
    type ("11/16", enter);
    const auto menu = s.ruler->getFlagMenu (s.flagAt (32.0));
    REQUIRE (findMenuItem (menu, { "11/16" }) != nullptr);
    CHECK (findMenuItem (menu, { "11/16" })->isTicked);

    for (const auto* text : { "5/3", "0/4", "40/4", "waltz", "", "4" })
    {
        CAPTURE (text);
        type (text, enter);
        CHECK (s.song() == juce::String ("0:4/4 32:11/16 56:4/4"));
    }

    type ("3/4", escape);
    CHECK (s.song() == juce::String ("0:4/4 32:11/16 56:4/4"));

    // Left open as another project opens, it goes, and types nothing into that one.
    REQUIRE (runMenuItem (s.ruler->getFlagMenu (s.flagAt (32.0)), { "Other..." }));
    REQUIRE (s.ruler->getTimeSignatureField().get() != nullptr);
    const auto other = createSong();
    setSong (s.screen.context, other.get());
    deliverChanges();
    CHECK (s.ruler->getTimeSignatureField().get() == nullptr);
    CHECK (s.song() == juce::String ("0:4/4"));
    setSong (s.screen.context, &s.screen.getSong());
}

TEST_CASE ("A time signature's flag dragged goes from bar line to bar line, the song changed as the mouse goes up, as one undo step")
{
    FlagScreen s;
    auto& song = s.screen.getSong();
    UndoCheck undo (song);
    const auto before = s.song();

    undo.check ("Move Time Signature Change",
                [&]
                {
                    Mouse mouse (*s.ruler);
                    mouse.press (s.middleOf (32.0));
                    mouse.dragTo (s.below (38.0));

                    // Shown where it would go, bar 11 (beat 40, as bars 9 and 10 are 4/4 with it there), and nothing changed yet.
                    mouse.dragTo (s.below (40.9));
                    CHECK (s.screen.playlist.getDragReadout() == juce::String ("3/4 from bar 11"));
                    CHECK (s.song() == before);
                    const auto& p = ui::getPalette (*s.ruler);
                    CHECK (s.paint().getPixelAt (s.screen.xOf (40.0), s.ruler->getHeight() / 2) == p.accent);
                    mouse.dragTo (s.below (42.3));
                    CHECK (s.screen.playlist.getDragReadout() == juce::String ("3/4 from bar 12"));
                    mouse.dragTo (s.below (41.5));
                    mouse.release();
                    mouse.pause();
                });
    deliverChanges();
    CHECK (s.song() == juce::String ("0:4/4 40:3/4 56:4/4"));
    CHECK (s.flags() == juce::String ("4/4 3/4 4/4"));
    CHECK (s.screen.playlist.getDragReadout().isEmpty());
    CHECK (s.paint().getPixelAt (s.screen.xOf (40.0), s.ruler->getHeight() / 2) != ui::getPalette (*s.ruler).accent);

    // To the song's start, no nearer than its second bar; and Escape on the way puts it back, leaving no step.
    Mouse mouse (*s.ruler);
    mouse.press (s.middleOf (40.0));
    mouse.dragTo (s.below (20.0));
    mouse.dragTo ({ 0, s.ruler->getHeight() - 9 });
    CHECK (s.screen.playlist.getDragReadout() == juce::String ("3/4 from bar 2"));
    const auto steps = song.getHistory().getUndoNames().size();
    s.screen.playlist.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK (s.screen.playlist.getDragReadout().isEmpty());
    mouse.dragTo (s.below (24.0));
    mouse.release();
    mouse.pause();
    deliverChanges();
    CHECK (s.song() == juce::String ("0:4/4 40:3/4 56:4/4"));
    CHECK (song.getHistory().getUndoNames().size() == steps);

    // The song's own stays at its start: a drag of its flag does nothing, not to the playhead either.
    mouse.press (s.middleOf (0.0));
    mouse.dragTo (s.below (12.0));
    mouse.dragTo (s.below (24.0));
    mouse.release();
    mouse.pause();
    deliverChanges();
    CHECK (s.song() == juce::String ("0:4/4 40:3/4 56:4/4"));
    CHECK (getPlayStart (s.screen.context) == BeatPosition());
    CHECK (juce::Component::getCurrentlyModalComponent() == nullptr); // no menu

    // With Ctrl, as anywhere on the ruler, the drag makes a loop.
    mouse.press (s.middleOf (40.0), ctrl);
    mouse.dragTo (s.below (46.0));
    mouse.dragTo (s.below (56.0));
    mouse.release();
    mouse.pause();
    deliverChanges();
    CHECK (s.song() == juce::String ("0:4/4 40:3/4 56:4/4"));
    REQUIRE (getLoop (s.screen.context).has_value());
    CHECK (getLoop (s.screen.context)->getEnd() == beatAt (56.0));
    undo.walkBackAndForth();
    checkSong (song);
}

TEST_CASE ("A flag's drag ends as another project opens, and changes nothing where its time signature went meanwhile")
{
    FlagScreen s;
    Mouse mouse (*s.ruler);

    // Another project, which has a change at the same beat.
    const auto other = createSong();
    setTimeSignatureChanges (*other, { { beatAt (0.0), { 4, 4 } }, { beatAt (32.0), { 6, 8 } } });
    mouse.press (s.middleOf (32.0));
    mouse.dragTo (s.below (38.0));
    mouse.dragTo (s.below (44.0));
    setSong (s.screen.context, other.get());
    deliverChanges();
    s.screen.playlist.zoomTo ({ beatAt (0.0), beatAt (s.screen.lanes->getWidth() / 12.0) });
    mouse.dragTo (s.below (48.0));
    mouse.release();
    mouse.pause();
    deliverChanges();
    CHECK (s.song() == juce::String ("0:4/4 32:6/8"));
    setSong (s.screen.context, &s.screen.getSong());
    deliverChanges();
    s.screen.playlist.zoomTo ({ beatAt (0.0), beatAt (s.screen.lanes->getWidth() / 12.0) });

    // Gone from the song in the middle of its drag.
    mouse.press (s.middleOf (32.0));
    mouse.dragTo (s.below (38.0));
    mouse.dragTo (s.below (44.0));
    deleteTimeSignatureChange (s.screen.context, beatAt (32.0));
    deliverChanges();
    const auto left = s.song();
    mouse.dragTo (s.below (48.0));
    mouse.release();
    mouse.pause();
    deliverChanges();
    CHECK (s.song() == left);
}

TEST_CASE ("A flag under the pointer lights and says what it is, how short the bar before it is, and what the mouse does there")
{
    FlagScreen s;
    Mouse mouse (*s.ruler);
    const auto colourOf = [&s] (double beat)
    {
        const auto area = s.flagAt (beat).area.toNearestInt();
        return s.paint().getPixelAt (area.getX() + 2, area.getCentreY());
    };
    const auto plain = colourOf (32.0);

    mouse.moveTo (s.middleOf (32.0));
    CHECK (colourOf (32.0) != plain);
    CHECK (colourOf (56.0) == plain);
    CHECK (s.ruler->getDescription() == juce::String ("3/4 from bar 9. Click for others, or to delete it; drag it to another bar."));
    mouse.moveTo (s.middleOf (0.0));
    CHECK (s.ruler->getDescription() == juce::String ("4/4 from the start. Click for other time signatures."));

    setTimeSignatureAt (s.screen.context, beatAt (32.0), { 7, 8 });
    deliverChanges();
    mouse.moveTo (s.middleOf (56.0));
    CHECK (
        s.ruler->getDescription()
        == juce::String ("4/4 from bar 16, after a bar 1 beat short. Click to complete that bar, for other time signatures, or to delete "
                         "this one; drag it to another bar."));

    // Kept in view at the left, its start out of view: it can be changed there, and doesn't drag.
    s.screen.playlist.setViewStart (beatAt (40.0));
    CHECK (s.flags().startsWith ("7/8* 4/4"));
    mouse.moveTo (s.middleOf (32.0));
    CHECK (s.ruler->getDescription() == juce::String ("7/8 from bar 9. Click for others."));
    mouse.press (s.middleOf (32.0));
    mouse.dragTo (s.below (46.0));
    mouse.dragTo (s.below (50.0));
    mouse.release();
    mouse.pause();
    CHECK (s.song() == juce::String ("0:4/4 32:7/8 56:4/4"));
    REQUIRE (runMenuItem (s.ruler->getFlagMenu (s.flagAt (32.0)), { "3/4" }));
    CHECK (s.song() == juce::String ("0:4/4 32:3/4 56:4/4"));

    // Off the flags, the ruler's own words.
    mouse.moveTo (s.below (52.0));
    CHECK (s.ruler->getDescription().startsWith ("Drag along the top to loop part of the song"));
}

TEST_CASE ("A ruler's menu adds a time signature from the bar under the pointer on")
{
    PlaylistScreen screen;
    auto* strip = dynamic_cast<ui::SectionsStrip*> (findComponentWithTitle (screen.playlist, "Sections"));
    REQUIRE (strip != nullptr);
    screen.playlist.zoomTo ({ beatAt (0.0), beatAt (screen.lanes->getWidth() / 12.0) });
    UndoCheck undo (screen.getSong());

    const auto menu = strip->getMenuAt (beatAt (14.7)); // which a right-click on the ruler opens too
    REQUIRE (findMenuItem (menu, { "Add Time Signature Here", "4/4" }) != nullptr);
    CHECK (findMenuItem (menu, { "Add Time Signature Here", "4/4" })->isTicked);
    undo.check ("Add Time Signature Change", [&] { REQUIRE (runMenuItem (menu, { "Add Time Signature Here", "3/4" })); });
    CHECK (getTimeSignatureChanges (screen.context)[1] == TimeSignatureChange { beatAt (12.0), { 3, 4 } });

    // Typed, over the place.
    REQUIRE (runMenuItem (strip->getMenuAt (beatAt (26.0)), { "Add Time Signature Here", "Other..." }));
    auto* ruler = dynamic_cast<ui::TimelineRuler*> (findComponentWithTitle (screen.playlist, "Timeline"));
    REQUIRE (ruler != nullptr);
    auto* field = ruler->getTimeSignatureField().get();
    REQUIRE (field != nullptr);
    field->setText ("5/4", juce::dontSendNotification);
    field->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
    deliverChanges();
    REQUIRE (getTimeSignatureChanges (screen.context).size() == 3);
    CHECK (getTimeSignatureChanges (screen.context)[2] == TimeSignatureChange { beatAt (24.0), { 5, 4 } });
}

TEST_CASE ("The piano roll's bars, its grid and its flags follow the song's time signatures from its clip's start on")
{
    // A clip of 4/4 from bar 7, with 3/4 from bar 9: its first two bars are four beats long, and the rest three.
    PianoRollScreen screen;
    auto& song = screen.getSong();
    setTimeSignatureChanges (song, { { beatAt (0.0), { 4, 4 } }, { beatAt (32.0), { 3, 4 } } });
    const auto clip = insertMidiClip (song, screen.tracks[0], { beatAt (24.0), beatAt (41.0) }, nullptr);
    getSelection (screen.context).selectOnly (clip);
    deliverChanges();
    auto& editor = screen.pianoRoll;
    editor.zoomTo ({ beatAt (24.0), beatAt (41.0) });
    auto* ruler = dynamic_cast<ui::TimelineRuler*> (findComponentWithTitle (editor, "Timeline"));
    REQUIRE (ruler != nullptr);
    const auto columnsOfBars = [&]
    {
        juce::Image image (juce::Image::ARGB, ruler->getWidth(), ruler->getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        ruler->paintEntireComponent (g, false);
        std::vector<double> beats;

        for (const auto& label : ruler->getLabelsPainted())
            if (! label.text.containsChar ('.'))
                beats.push_back (std::round (editor.getView().xToBeat (label.x - (float) ui::RulerTint::numberGap).inBeats() * 100.0)
                                 / 100.0);

        return beats;
    };
    CHECK (editor.getTimeOrigin() == beatAt (24.0));
    const auto starts = columnsOfBars();
    REQUIRE (starts.size() >= 5);
    CHECK (starts[0] == doctest::Approx (24.0).epsilon (0.001));
    CHECK (starts[1] == doctest::Approx (28.0).epsilon (0.001));
    CHECK (starts[2] == doctest::Approx (32.0).epsilon (0.001));
    CHECK (starts[3] == doctest::Approx (35.0).epsilon (0.001));
    CHECK (starts[4] == doctest::Approx (38.0).epsilon (0.001));

    // Its flags: the song's in effect where the clip starts, which doesn't drag, and the change in it, by the ruler's bars.
    auto flags = ruler->getFlags();
    CHECK (FlagScreen::describe (flags) == juce::String ("4/4* 3/4"));
    REQUIRE (flags.size() == 2);
    CHECK (flags[0].bar == 0);
    CHECK (flags[1].bar == 2);
    CHECK (findMenuItem (ruler->getFlagMenu (flags[1]), { "3/4 from bar 3" }) != nullptr);
    Mouse mouse (*ruler);
    mouse.moveTo (flags[1].area.getCentre().toInt());
    CHECK (ruler->getDescription().startsWith ("3/4 from bar 3."));

    // Its bars snap so, and places and lengths read so.
    auto settings = editor.getGrid();
    settings.adaptive = false;
    settings.fixedLevel = GridSettings::barLevel;
    editor.setGrid (settings);
    CHECK (editor.snap (beatAt (36.4), {}) == beatAt (35.0));
    CHECK (editor.snap (beatAt (36.6), {}) == beatAt (38.0));
    CHECK (editor.describePlace (beatAt (36.0)) == juce::String ("4.2.1"));
    CHECK (editor.describeSpan (beatAt (28.0), beatAt (35.0)) == juce::String ("2.1.1, 2 bars long"));

    // A note nudged by a bar goes to the same place in the next, however long the one between is.
    const auto note = phazite::addNote (screen.context, clip, 60, beatAt (29.0), BeatDuration::fromBeats (1.0), 100);
    screen.selection().selectNotes ({ note });
    deliverChanges();
    editor.nudgeSelection (1);
    REQUIRE (screen.getSelected().size() == 1);
    CHECK (screen.get (screen.getSelected()[0]).start == beatAt (33.0));
    editor.nudgeSelection (1);
    CHECK (screen.get (screen.getSelected()[0]).start == beatAt (36.0));
    editor.nudgeSelection (-1);
    editor.nudgeSelection (-1);
    CHECK (screen.get (screen.getSelected()[0]).start == beatAt (29.0));

    // A clip that starts at a change, after a bar the change cuts short: its bar 1 has the flag, which drags and says nothing of
    // the bar before, which this ruler doesn't show and its menu doesn't complete.
    setTimeSignatureAt (screen.context, beatAt (0.0), { 5, 4 });
    const auto atChange = insertMidiClip (song, screen.tracks[0], { beatAt (50.0), beatAt (59.0) }, nullptr);
    setTimeSignatureChanges (song, { { beatAt (0.0), { 4, 4 } }, { beatAt (50.0), { 3, 4 } } });
    getSelection (screen.context).selectOnly (atChange);
    deliverChanges();
    flags = ruler->getFlags();
    REQUIRE (FlagScreen::describe (flags) == juce::String ("3/4"));
    CHECK_FALSE (flags[0].startsEarlier);
    mouse.moveTo (flags[0].area.getCentre().toInt());
    CHECK (ruler->getDescription() == juce::String ("3/4 from bar 1. Click for others, or to delete it; drag it to another bar."));
    CHECK (findMenuItem (ruler->getFlagMenu (flags[0]), { "Delete Time Signature Change" }) != nullptr);
    setTimeSignatureChanges (song, { { beatAt (0.0), { 4, 4 } }, { beatAt (32.0), { 3, 4 } } });

    // In a clip that starts inside a bar, a drag says the bar the flag will have there: from beat 26, bars start at 26, 30 and
    // 34, and one dropped at the song's bar line at 36 starts the fourth.
    const auto inside = insertMidiClip (song, screen.tracks[1], { beatAt (26.0), beatAt (50.0) }, nullptr);
    getSelection (screen.context).selectOnly (inside);
    deliverChanges();
    editor.zoomTo ({ beatAt (26.0), beatAt (50.0) });
    flags = ruler->getFlags();
    REQUIRE (flags.size() == 2);
    mouse.press (flags[1].area.getCentre().toInt());
    mouse.dragTo ({ juce::roundToInt (editor.getView().beatToX (beatAt (34.0))), ruler->getHeight() - 9 });
    mouse.dragTo ({ juce::roundToInt (editor.getView().beatToX (beatAt (36.2))), ruler->getHeight() - 9 });
    CHECK (editor.getDragReadout() == juce::String ("3/4 from bar 4"));
    mouse.release();
    mouse.pause();
    deliverChanges();
    flags = ruler->getFlags();
    REQUIRE (flags.size() == 2);
    CHECK (flags[1].change.beat == beatAt (36.0));
    CHECK (flags[1].bar == 3);
    setTimeSignatureChanges (song, { { beatAt (0.0), { 4, 4 } }, { beatAt (32.0), { 3, 4 } } });

    // A clip that lies in 3/4 whole has its flag all the same: the song has two.
    const auto later = insertMidiClip (song, screen.tracks[0], { beatAt (44.0), beatAt (50.0) }, nullptr);
    getSelection (screen.context).selectOnly (later);
    deliverChanges();
    flags = ruler->getFlags();
    CHECK (FlagScreen::describe (flags) == juce::String ("3/4*"));
}

TEST_CASE ("Each time signature has a grid of its own at a zoom, whichever the view starts in, and the grid's button names the one there")
{
    // 4/4, and 6/8 from beat 32, whose beats are half as wide: at 24 pixels a quarter note, 4/4's beats, and 6/8's bars.
    PlaylistScreen screen;
    auto& editor = screen.playlist;
    setTimeSignatureChanges (screen.getSong(), { { beatAt (0.0), { 4, 4 } }, { beatAt (32.0), { 6, 8 } } });
    editor.setGrid (GridSettings {}); // adaptive
    const auto width = screen.lanes->getWidth() / 24.0;
    const auto getButtonText = [&editor]
    {
        auto* button = dynamic_cast<juce::Button*> (findComponentWithTitle (editor.getToolRow(), "Grid"));
        REQUIRE (button != nullptr);
        return button->getButtonText();
    };

    for (const auto from : { 20.0, 34.0 })
    {
        CAPTURE (from);
        editor.zoomTo ({ beatAt (from), beatAt (from + width) });
        deliverChanges();
        CHECK (editor.snap (beatAt (30.6), {}) == beatAt (31.0));
        CHECK (editor.snap (beatAt (36.6), {}) == beatAt (38.0));
        CHECK (describeGridStep (editor.getGridStep()) == juce::String (from < 32.0 ? "Beat" : "Bar"));
    }

    // The button follows a scroll past the change, and a change of the song under the view.
    editor.setViewStart (beatAt (0.0));
    CHECK (getButtonText().startsWith ("Beat"));
    editor.setViewStart (beatAt (40.0));
    CHECK (getButtonText().startsWith ("Bar"));
    setTimeSignatureAt (screen.context, beatAt (32.0), { 3, 4 });
    deliverChanges();
    editor.tickNow();
    CHECK (getButtonText().startsWith ("Beat"));
}
} // namespace phazite::test
