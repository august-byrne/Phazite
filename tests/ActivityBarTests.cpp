// SPDX-License-Identifier: AGPL-3.0-or-later
// The activity bar down the window's left edge and the left panel's two views, the browser and the versions
// (docs/design/versions.md: What the user sees), in the whole window as the app builds it.
#include "AppScreen.h"
#include "PaintCheck.h"
#include "TestClips.h"
#include "TestSong.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/UndoHistory.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/MixerModel.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"
#include "player/transport/internal/Playback.h"
#include "ui/shell/ActivityBar.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/versions/BranchPicker.h"
#include "ui/versions/VersionsView.h"

#include <PhaziteText/app.h>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <vector>

namespace
{
using phazite::ui::LeftView;
using phazite::ui::Panel;

struct Screen : public phazite::test::AppScreen
{
    Screen()
    {
        session.openAtStartup();
        phazite::test::dispatchPendingMessages();
        waitForVersions();
    }

    phazite::ui::ActivityBar& getBar()
    {
        const auto bars = phazite::test::findAll<phazite::ui::ActivityBar> (shell);
        REQUIRE (bars.size() == 1);
        return *bars[0];
    }

    phazite::ui::VersionsView& getVersionsView()
    {
        // In the left panel, here or in its own window.
        const auto views = phazite::test::findAll<phazite::ui::VersionsView> (shell.getPanel (Panel::left));
        REQUIRE (views.size() == 1);
        return *views[0];
    }

    void click (juce::Component& component)
    {
        phazite::test::Mouse mouse (component);
        mouse.click (component.getLocalBounds().getCentre());
        phazite::test::dispatchPendingMessages();
    }

    // A first save's copy done first (a commit of a new project saves it, in the background: the window holds meanwhile),
    // then what the history writes.
    void waitForVersions()
    {
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! session.getContext().isHoldingForWork(); }));
        REQUIRE (phazite::test::waitForVersionHistory (session.getContext()));
    }

    bool leftShows (LeftView view) { return shell.getPanel (Panel::left).isShowing() && shell.getPanelLayout().leftView == view; }

    // Save Version clicked with a name typed (or none), and the version's id once it is written.
    juce::String saveVersion (const juce::String& name = {})
    {
        auto& context = session.getContext();
        const auto before = phazite::getVersions (context).size();
        auto& view = getVersionsView();
        view.getMessageField().setText (name);
        phazite::test::dispatchPendingMessages(); // a text field tells what changed in it after the change

        // Commit is there once the view has heard of a change to commit (a few times a second).
        REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getSaveButton().isEnabled(); }));
        click (view.getSaveButton());
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [&context, before] { return phazite::getVersions (context).size() > before && ! phazite::isSavingVersion (context); }));
        waitForVersions();
        return phazite::getLastVersion (context)->id;
    }

    // A command run on the branch the branch button's menu picks, or on the version the history selects (none for Now), as
    // the menus run them.
    void onBranch (const juce::String& name, const char* command)
    {
        for (const auto& branch : phazite::getBranches (session.getContext()))
            if (branch.name == name)
                phazite::selectBranch (session.getContext(), branch.id);

        REQUIRE (registry.invoke (command));
        waitForVersions();
    }

    void onVersion (const juce::String& version, const char* command)
    {
        phazite::selectVersion (session.getContext(), version);
        REQUIRE (registry.invoke (command));
        waitForVersions();
    }

    void setFirstTrackVolume (float value)
    {
        auto& context = session.getContext();
        auto volume = phazite::getVolume (context, phazite::getTrackIDs (*phazite::findSong (context)).front());
        volume.setValue (value);
    }

    // Whether an item of the status bar shows a text (the branch's name, say), which it never does of a branch (2026-12-12).
    bool statusBarSays (const juce::String& text)
    {
        for (auto* child : shell.getStatusBar().getChildren())
            if (auto* item = dynamic_cast<juce::Button*> (child);
                item != nullptr && item->isVisible() && item->getButtonText().contains (text))
                return true;

        return false;
    }
};
} // namespace

TEST_CASE ("The activity bar's icons show or hide their views in the left panel, and the bar stays")
{
    Screen screen;
    auto& bar = screen.getBar();
    CHECK (bar.isShowing());
    CHECK (bar.getX() == phazite::ui::Shell::cardGap); // in its card, the cards' gap from the window's side
    CHECK (bar.getWidth() == phazite::ui::Shell::activityBarWidth);
    CHECK (screen.leftShows (LeftView::browser));
    CHECK (bar.isMarked (LeftView::browser));
    CHECK_FALSE (bar.isMarked (LeftView::versions));

    // The other icon: its view in the panel.
    screen.click (bar.getButton (LeftView::versions));
    CHECK (screen.leftShows (LeftView::versions));
    CHECK (screen.getVersionsView().isShowing());
    CHECK (bar.isMarked (LeftView::versions));
    CHECK_FALSE (bar.isMarked (LeftView::browser));

    // The icon of the view that shows: the panel hides, and no icon is marked; the bar stays.
    screen.click (bar.getButton (LeftView::versions));
    CHECK_FALSE (screen.shell.getPanel (Panel::left).isShowing());
    CHECK_FALSE (bar.isMarked (LeftView::versions));
    CHECK_FALSE (bar.isMarked (LeftView::browser));
    CHECK (bar.isShowing());

    // While it is hidden, any icon shows its view.
    screen.click (bar.getButton (LeftView::browser));
    CHECK (screen.leftShows (LeftView::browser));

    // The panel's own switch hides the view, and shows it again as it was.
    REQUIRE (screen.registry.invoke ("view.versions"));
    CHECK (screen.leftShows (LeftView::versions));
    REQUIRE (screen.registry.invoke ("view.toggleLeftPanel"));
    CHECK_FALSE (screen.shell.getPanel (Panel::left).isShowing());
    CHECK (bar.isShowing());
    REQUIRE (screen.registry.invoke ("view.toggleLeftPanel"));
    CHECK (screen.leftShows (LeftView::versions));

    // Another panel filling the window: the bar stays, and an icon brings the panels back.
    REQUIRE (screen.registry.invoke ("view.maximizeSong"));
    CHECK_FALSE (screen.shell.getPanel (Panel::left).isShowing());
    CHECK (bar.isShowing());
    CHECK_FALSE (bar.isMarked (LeftView::versions));
    screen.click (bar.getButton (LeftView::versions));
    CHECK (screen.leftShows (LeftView::versions));
    CHECK_FALSE (screen.shell.getPanelLayout().getMaximized().has_value());

    // The settings keep which view the panel shows.
    CHECK (screen.services.settings.get (phazite::Settings::panelLayout).contains ("leftView=versions"));
}

TEST_CASE ("A view an icon shows has the keys, not a text field in it; hidden with them, they go to the playlist, never to the "
           "title bar's buttons")
{
    Screen screen;
    auto& bar = screen.getBar();
    auto& left = screen.shell.getPanel (Panel::left);

    for (const auto view : { LeftView::browser, LeftView::versions })
    {
        CAPTURE ((int) view);

        // Shown by its icon, the view has the keys: the view itself, not the browser's search or the commit's message, so
        // that Space plays on (the owner, 2026-11-07).
        if (! screen.leftShows (view))
            screen.click (bar.getButton (view));

        if (! juce::Component::getCurrentlyFocusedComponent() || ! left.isParentOf (juce::Component::getCurrentlyFocusedComponent()))
        {
            screen.click (bar.getButton (view)); // hides it
            screen.click (bar.getButton (view)); // and shows it again, with the keys
        }

        REQUIRE (screen.leftShows (view));
        auto* focused = juce::Component::getCurrentlyFocusedComponent();
        REQUIRE (focused != nullptr);
        CHECK (left.isParentOf (focused));
        CHECK (dynamic_cast<juce::TextEditor*> (focused) == nullptr);
        CHECK (focused->getTitle() == juce::String (view == LeftView::browser ? "Browser" : "Versions"));

        // Hidden by its icon while it has them: the playlist, the editor in use, takes them, and no button of the title bar
        // shows a focus ring.
        screen.click (bar.getButton (view));
        REQUIRE_FALSE (left.isShowing());
        focused = juce::Component::getCurrentlyFocusedComponent();
        REQUIRE (focused != nullptr);
        CHECK_FALSE (screen.shell.getTitleBar().isParentOf (focused));
        CHECK (dynamic_cast<phazite::ui::Playlist*> (focused) != nullptr);
    }
}

TEST_CASE ("The left panel in a window of its own shows the view an icon picks, there")
{
    Screen screen;
    auto& bar = screen.getBar();
    screen.shell.setDetached (Panel::left, true);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.shell.isDetached (Panel::left));

    screen.click (bar.getButton (LeftView::versions));
    CHECK (screen.shell.getPanelLayout().leftView == LeftView::versions);
    CHECK (screen.getVersionsView().isVisible());
    CHECK (bar.isMarked (LeftView::versions));

    // The same icon again leaves it in its window: closing the window puts the panel back.
    screen.click (bar.getButton (LeftView::versions));
    CHECK (screen.shell.isDetached (Panel::left));
    screen.shell.setDetached (Panel::left, false);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.leftShows (LeftView::versions));
}

TEST_CASE ("Save Version saves the project and a version, named as typed, and the history lists it after the first version")
{
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("view.versions"));
    REQUIRE (screen.registry.invoke ("track.add")); // a new project starts with none
    auto& view = screen.getVersionsView();
    CHECK (view.getNumHistoryRows() == 2); // the changes' row, and the first version
    CHECK (view.describeHistoryRow (0) == "Changes Since the Last Version");
    CHECK (view.describeHistoryRow (1).startsWith ("First version, now, on main"));

    view.getMessageField().setText ("First idea\nDrums only");
    phazite::test::dispatchPendingMessages(); // a text field tells what changed in it after the change
    CHECK (phazite::getVersionDraftName (context) == "First idea");
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getSaveButton().isEnabled(); })); // the track added
    screen.click (view.getSaveButton());
    screen.waitForVersions();
    phazite::test::dispatchMessagesUntil ([&view] { return view.getNumHistoryRows() == 3; });

    REQUIRE (view.getNumHistoryRows() == 3);
    CHECK (view.describeHistoryRow (1).startsWith ("First idea, now, on main. Drums only"));
    CHECK (view.getMessageField().getText().isEmpty()); // ready for the next one
    CHECK_FALSE (screen.session.isUntitled());          // its first save asked where it goes
    CHECK (screen.session.getProject()->getFolder().getChildFile ("Versions").isDirectory());
    CHECK (view.getBranchButton().getButtonText().startsWith ("main"));
    CHECK_FALSE (screen.statusBarSays ("main")); // the branch is the Versions view's

    // A change since: the changes list names it with its letter, the Versions icon counts it, and a click on it selects its track.
    const auto tracks = phazite::getTrackIDs (*phazite::findSong (context));
    REQUIRE_FALSE (tracks.empty());
    auto volume = phazite::getVolume (context, tracks.front());
    volume.setValue (0.4f);
    phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; });
    REQUIRE (view.getNumChanges() == 1);
    CHECK (view.describeChange (0).endsWith (": volume"));
    CHECK (view.getChangeLetter (0) == "M");
    CHECK (view.getChangesHeading() == "Changes");
    CHECK (view.getChangesSection().getDescription() == "1"); // its badge's count
    CHECK (screen.getBar().getVersionsBadge() == 1);

    context.getSongSelection().selectOnly (phazite::TrackID());
    auto& list = view.getChangesList();
    phazite::test::Mouse mouse (list);
    mouse.click (list.getRowPosition (0, true).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (context.getSongSelection().getTracks() == std::vector<phazite::TrackID> { tracks.front() });
}

TEST_CASE ("A commit selected in the graph is what Restore and Compare with Working Tree act on")
{
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    view.getMessageField().setText ("One");
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getSaveButton().isEnabled(); }));
    screen.click (view.getSaveButton());
    screen.waitForVersions();
    view.getMessageField().setText ("Two");
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getSaveButton().isEnabled(); }));
    screen.click (view.getSaveButton());
    screen.waitForVersions();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumHistoryRows() == 4; }));

    // A click on the older commit selects it; Compare with Working Tree lists what differs from it, until Done.
    auto& history = view.getHistoryList();
    phazite::test::Mouse mouse (history);
    mouse.click (history.getRowPosition (2, true).getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (view.describeHistoryRow (2).startsWith ("One"));
    CHECK (phazite::getSelectedVersion (context) == phazite::getVersions (context)[1].id);
    CHECK (phazite::getCurrentName (*screen.registry.find ("version.bringBack")) == "Restore \"One\"");

    REQUIRE (screen.registry.invoke ("version.takeFrom"));
    screen.waitForVersions(); // the commit read on the history's thread first (known bug 126)
    CHECK (view.getChangesHeading() == "Compare with \"One\"");
    CHECK (view.getDoneButton().isShowing());
    CHECK (phazite::test::dispatchMessagesUntil (
        [&view] { return view.getNumChanges() == 1; })); // the track added since, worked out in the background
    screen.click (view.getDoneButton());
    CHECK (view.getChangesHeading() == "Changes");
    CHECK_FALSE (view.getDoneButton().isShowing());

    // Restore: the song as it was then, one undo step.
    REQUIRE (screen.registry.invoke ("version.bringBack"));
    CHECK (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
    CHECK (screen.registry.invoke ("edit.undo"));
}

TEST_CASE ("The branch button names the branch the song is on from the start, and the graph shows each commit on its branch")
{
    Screen screen;
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    CHECK (view.getBranchButton().isShowing()); // main, from the initial commit
    screen.saveVersion ("First");
    CHECK (view.getBranchButton().getButtonText().startsWith ("main"));

    // A branch from Now: the song goes on there, and its version is on its line.
    screen.onVersion ({}, "version.newBranch");
    CHECK (view.getBranchButton().getButtonText().startsWith ("idea-2"));
    CHECK_FALSE (screen.statusBarSays ("idea-2"));
    screen.setFirstTrackVolume (0.4f);
    screen.saveVersion ("Quieter");
    REQUIRE (view.getNumHistoryRows() == 4);
    CHECK (view.describeHistoryRow (1).startsWith ("Quieter, now, on idea-2"));
    CHECK (view.describeHistoryRow (2).startsWith ("First, now, on main"));

    // Back on Main, the same view shows it.
    screen.onBranch ("main", "version.switchBranch");
    CHECK (view.getBranchButton().getButtonText().startsWith ("main"));
    CHECK (screen.getVersionsView().getNumHistoryRows() == 4);
    juce::ignoreUnused (view.createComponentSnapshot (view.getLocalBounds())); // its lines and dots drawn
}

TEST_CASE ("A merge's lines show in the Versions view, what it will bring, and Merge takes them all")
{
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    screen.saveVersion ("First");
    screen.onVersion ({}, "version.newBranch");
    screen.setFirstTrackVolume (0.4f);
    const auto quieter = screen.saveVersion ("Quieter");
    screen.onBranch ("main", "version.switchBranch");

    screen.onVersion (quieter, "version.merge");
    REQUIRE (view.getLines() == phazite::ui::VersionsView::Lines::merge);
    CHECK (view.getChangesHeading() == "Merge \"Quieter\" into main");
    CHECK (view.getMergeButton().isShowing());
    CHECK (view.getCancelButton().isShowing());
    REQUIRE (view.getNumChanges() == 1);
    CHECK (view.describeChange (0).endsWith (", Modified: volume"));
    CHECK (view.getChangeLetter (0) == "M");
    juce::ignoreUnused (view.createComponentSnapshot (view.getLocalBounds()));

    // A click on a line takes nothing and leaves nothing out: Merge takes every line.
    auto& list = view.getChangesList();
    phazite::test::Mouse mouse (list);
    mouse.click (list.getRowPosition (0, true).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (view.getLines() == phazite::ui::VersionsView::Lines::merge);
    CHECK (view.describeChange (0).endsWith (", Modified: volume"));

    // Merge: the changes again, the merged line among them, until the version that finishes it.
    screen.click (view.getMergeButton());
    CHECK (view.getLines() == phazite::ui::VersionsView::Lines::changes);
    CHECK_FALSE (view.getMergeButton().isVisible());
    CHECK (phazite::isMerging (context));
    CHECK (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
    screen.saveVersion();
    CHECK_FALSE (phazite::isMerging (context));
    CHECK (view.describeHistoryRow (1).startsWith ("Merge idea-2, now, on main"));
    juce::ignoreUnused (view.createComponentSnapshot (view.getLocalBounds()));

    // Cancel closes a merge's list, taking nothing.
    screen.onVersion ({}, "version.newBranch");
    screen.setFirstTrackVolume (0.8f);
    const auto louder = screen.saveVersion ("Louder");
    screen.onBranch ("main", "version.switchBranch");
    screen.onVersion (louder, "version.merge");
    REQUIRE (view.getLines() == phazite::ui::VersionsView::Lines::merge);
    screen.click (view.getCancelButton());
    CHECK (view.getLines() == phazite::ui::VersionsView::Lines::changes);
    CHECK_FALSE (phazite::isMerging (context));
    CHECK (view.getNumChanges() == 0);
}

TEST_CASE ("A merge's clashes list in the Versions view after Merge, each with whose value the song has, until the next version")
{
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    screen.saveVersion ("First");
    screen.onVersion ({}, "version.newBranch");
    screen.setFirstTrackVolume (0.2f);
    const auto theirs = screen.saveVersion ("Much quieter");
    screen.onBranch ("main", "version.switchBranch");
    screen.setFirstTrackVolume (0.4f);
    screen.saveVersion ("Quieter");

    screen.onVersion (theirs, "version.merge");
    REQUIRE (view.getNumChanges() == 1);
    CHECK (view.describeChange (0).endsWith (", conflict"));
    screen.click (view.getMergeButton());

    REQUIRE (view.getLines() == phazite::ui::VersionsView::Lines::clashes);
    CHECK (view.getChangesHeading() == "Merge Changes");
    CHECK (view.getChangesSection().getDescription() == "1"); // its badge's count
    CHECK (view.describeChange (0).contains (", This branch: "));
    juce::ignoreUnused (view.createComponentSnapshot (view.getLocalBounds()));

    // A value chosen, as the clash's menu chooses it.
    REQUIRE (phazite::chooseClash (context, 0, 2));
    CHECK (view.describeChange (0).contains (", idea-2: "));

    // The next version finishes the merge.
    screen.saveVersion();
    CHECK (view.getLines() == phazite::ui::VersionsView::Lines::changes);
    CHECK (view.getNumChanges() == 0);
}

TEST_CASE ("With a bounce, each version saved is bounced; its play mark hears it, the transport bar says so, and the room shows")
{
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("view.versions"));
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getTrackIDs (*phazite::findSong (context)).front();
    REQUIRE (
        phazite::test::addMidiClip (*phazite::findSong (context), track, { phazite::test::at (0.0), phazite::test::at (4.0) }).isValid());
    auto& view = screen.getVersionsView();

    // The transport bar's A/B shows only while there is a version to compare with: it has nothing that can't be used.
    const auto compareShows = [&screen]
    {
        auto* compare = phazite::test::findComponentWithTitle (screen.shell, "A/B");
        return compare != nullptr && compare->isVisible();
    };

    CHECK_FALSE (compareShows());

    // Bounce Each Version, in Save Version's menu, which the settings keep.
    CHECK_FALSE (screen.registry.find ("version.bounceEach")->isTicked());
    REQUIRE (screen.registry.invoke ("version.bounceEach"));
    CHECK (view.getSaveButton().getButtonText() == "Save Version and Bounce");
    CHECK (screen.services.settings.get (phazite::Settings::versionBounce));
    CHECK (phazite::getBounceWithVersion (context));

    screen.saveVersion ("Bounced");
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.progressHost.finished.isEmpty(); }));
    CHECK (screen.progressHost.finished[0] == "Bouncing \"Bounced\": ok");
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.describeHistoryRow (1).contains (", with a bounce"); }));
    CHECK (view.getRoomText().startsWith ("Versions take "));
    CHECK (view.getRoomText().contains (", bounces "));
    juce::ignoreUnused (view.createComponentSnapshot (view.getLocalBounds())); // the play marks drawn

    // Its play mark hears it, and the transport bar says so; Now's, the song again.
    auto& history = view.getHistoryList();
    phazite::test::Mouse mouse (history);
    mouse.click (view.getPlayMarkPosition (1).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getHeardVersion (context) == phazite::getLastVersion (context)->id);
    CHECK (view.describeHistoryRow (1).contains (", heard"));

    const auto hearing = [&screen]
    {
        for (auto* label : phazite::test::findAll<juce::Label> (screen.shell))
            if (label->getTitle() == "Hearing")
                return label->isVisible() ? label->getText() : juce::String();

        return juce::String ("(none)");
    };

    CHECK (hearing() == "Hearing: Bounced");
    CHECK (compareShows()); // a press hears the song again
    mouse.click (view.getPlayMarkPosition (0).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getHeardVersion (context).isEmpty());
    CHECK (hearing().isEmpty());
    CHECK (view.describeHistoryRow (0) == "Changes Since the Last Version, heard");
    phazite::stopAndReturn (*phazite::findSong (context));

    // An older version without one: bounced in the background, its row saying so while it renders.
    REQUIRE (screen.registry.invoke ("version.bounceEach")); // off
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto third = screen.saveVersion ("Third");
    REQUIRE (screen.registry.invoke ("track.add"));
    screen.saveVersion ("Fourth");
    phazite::selectVersion (context, third);
    REQUIRE (screen.registry.invoke ("version.bounce"));
    REQUIRE (view.describeHistoryRow (2).startsWith ("Third"));
    CHECK (view.describeHistoryRow (2).contains (", bouncing"));
    CHECK (phazite::test::dispatchMessagesUntil ([&view] { return view.describeHistoryRow (2).contains (", with a bounce"); }));
}

TEST_CASE ("The activity bar's icons are switches screen readers name, with tooltips that name their keys")
{
    Screen screen;
    auto& bar = screen.getBar();

    for (const auto view : phazite::ui::leftViews)
    {
        auto& button = bar.getButton (view);
        CHECK (button.getTitle() == phazite::ui::getLeftViewName (view));
        CHECK (button.isToggleable());
        CHECK (button.getTooltip().isNotEmpty());
        const auto handler = static_cast<juce::Component&> (button).createAccessibilityHandler(); // public as a component's
        REQUIRE (handler != nullptr);
        CHECK (handler->getRole() == juce::AccessibilityRole::toggleButton);
    }

    CHECK (bar.getButton (LeftView::browser).getToggleState());
}

TEST_CASE ("The activity bar's icon of the view that shows has its line at its right edge, facing the view, and no box behind it")
{
    Screen screen;
    auto& bar = screen.getBar();
    auto& shown = bar.getButton (LeftView::browser);
    auto& other = bar.getButton (LeftView::project);
    REQUIRE (shown.getToggleState());
    REQUIRE_FALSE (other.getToggleState());

    const auto p = phazite::ui::getPalette (bar);
    const auto paint = [&p] (juce::Component& component)
    {
        juce::Image image (juce::Image::ARGB, component.getWidth(), component.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        g.fillAll (p.surface);
        component.paintEntireComponent (g, false);
        return image;
    };

    const auto front = paint (shown), behind = paint (other);
    const auto middle = shown.getHeight() / 2;
    CHECK (front.getPixelAt (shown.getWidth() - 1, middle) != p.surface); // its line
    CHECK (front.getPixelAt (0, middle) == p.surface);                    // nothing at its left
    CHECK (front.getPixelAt (shown.getWidth() / 2, 2) == p.surface);      // nor a box above its icon
    CHECK (behind.getPixelAt (other.getWidth() - 1, middle) == p.surface);
}

TEST_CASE ("The Versions icon is the history's, a clock turning back, and the status bar names no branch: the Versions view and the "
           "command search pick one")
{
    // 2026-12-12: since 2026-11-20 the view is the song's history, versions and automatic saves alike, and a branch's icon and
    // a branch always in the status bar were a code tool's marks.
    Screen screen;
    auto& bar = screen.getBar();
    CHECK (bar.getIcon (LeftView::versions) == phazite::ui::Icon::history);
    CHECK (bar.getIcon (LeftView::browser) == phazite::ui::Icon::library);
    CHECK (bar.getIcon (LeftView::project) == phazite::ui::Icon::project);
    CHECK (bar.getIcon (LeftView::assistant) == phazite::ui::Icon::assistant);
    CHECK (bar.getIcon (LeftView::mixCheck) == phazite::ui::Icon::mixCheck);

    // With versions, on a branch of its own: the status bar says nothing of either.
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    screen.saveVersion ("First");
    screen.onVersion ({}, "version.newBranch");
    const auto branch = phazite::getCurrentBranch (screen.session.getContext());
    REQUIRE (branch.has_value());
    CHECK (branch->name == "idea-2");
    screen.setFirstTrackVolume (0.4f); // changes since its last version, which a star marked
    screen.shell.getStatusBar().refreshNow();
    CHECK_FALSE (screen.statusBarSays (branch->name));
    CHECK_FALSE (screen.statusBarSays ("*"));

    // The branch picker is where branches are used: the Versions view's branch button, and its command in the search.
    auto& view = screen.getVersionsView();
    CHECK (view.getBranchButton().isShowing());
    CHECK (view.getBranchButton().getButtonText().startsWith ("idea-2"));
    const auto* pick = screen.registry.find ("version.pickBranch");
    REQUIRE (pick != nullptr);
    CHECK (phazite::CommandRegistry::isEnabled (*pick));
}

TEST_CASE ("The settings sit alone at the foot of the activity bar, their menu holding the settings' commands")
{
    Screen screen;
    // The settings' icon is named after its command, which the main window registers (src/app/MainWindow.cpp), as here.
    REQUIRE (screen.registry.add (
        { .id = "options.settings", .name = phazite::text::app::commands::options::settings::name, .perform = [] {} }));
    screen.shell.refreshShortcutTexts();
    auto& bar = screen.getBar();
    auto& settings = bar.getSettingsButton();
    CHECK (settings.getBottom() == bar.getHeight() - phazite::ui::Shell::activityItemGap / 2);
    CHECK (settings.getTitle() == "Settings");
    CHECK (settings.getTooltip().isNotEmpty());

    // The bar holds the five views' icons and the settings', in that order for screen readers and for the keys, and nothing
    // else: no account's icon until an account does something.
    const std::vector<juce::Component*> icons { &bar.getButton (LeftView::browser),  &bar.getButton (LeftView::project),
                                                &bar.getButton (LeftView::versions), &bar.getButton (LeftView::assistant),
                                                &bar.getButton (LeftView::mixCheck), &settings };
    CHECK (juce::FocusTraverser().getAllComponents (&bar) == icons);
    CHECK (juce::KeyboardFocusTraverser().getAllComponents (&bar) == icons);

    // As VS Code's Manage menu: the command search, the settings' windows (the app's, of which this screen has Settings alone), the looks.
    const auto menu = bar.makeSettingsMenu();
    CHECK (phazite::test::findMenuItem (menu, { "Search Commands" }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "Mode" }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "Keymap" }) != nullptr);
}

TEST_CASE ("The settings' icon shows a badge while an update waits, as VS Code's Manage icon does, and screen readers say so")
{
    Screen screen;
    auto& bar = screen.getBar();
    auto& settings = bar.getSettingsButton();
    CHECK_FALSE (bar.showsUpdateBadge());
    CHECK (settings.getDescription().isEmpty());

    bar.showUpdateBadge (true);
    CHECK (bar.showsUpdateBadge());
    CHECK (settings.getDescription() == "an update is waiting");
    juce::ignoreUnused (bar.createComponentSnapshot (bar.getLocalBounds())); // the badge drawn

    bar.showUpdateBadge (false);
    CHECK_FALSE (bar.showsUpdateBadge());
    CHECK (settings.getDescription().isEmpty());
}

TEST_CASE ("Ctrl+Enter in the message saves a version, its first line the name; a change's Put Back shows under the pointer")
{
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    screen.saveVersion ("First");

    // A change: its row, its letter, and its Put Back only under the pointer (or selected).
    screen.setFirstTrackVolume (0.4f);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
    CHECK (view.getChangeLetter (0) == "M");
    CHECK (view.getPutBackPosition (0).isEmpty());
    auto& list = view.getChangesList();
    phazite::test::Mouse mouse (list);
    mouse.moveTo (list.getRowPosition (0, true).getCentre());
    REQUIRE_FALSE (view.getPutBackPosition (0).isEmpty());
    juce::ignoreUnused (view.createComponentSnapshot (view.getLocalBounds())); // the row lit, its arrow drawn

    // The message: Enter makes a new line, and Ctrl+Enter saves it, named by its first line, noted by the rest.
    auto& message = view.getMessageField();
    message.grabKeyboardFocus();
    message.setText ("Quieter");
    phazite::test::dispatchPendingMessages(); // JUCE sets its text again from what it was given, a message later
    message.moveCaretToEnd();
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    message.insertTextAtCaret ("The verse was too loud");
    phazite::test::dispatchPendingMessages();
    CHECK (message.getText() == "Quieter\nThe verse was too loud");
    const auto before = phazite::getVersions (context).size();
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::commandModifier, 0));
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&context, before] { return phazite::getVersions (context).size() > before && ! phazite::isSavingVersion (context); }));
    screen.waitForVersions();
    CHECK (phazite::getLastVersion (context)->name == "Quieter");
    CHECK (phazite::getLastVersion (context)->note == "The verse was too loud");
    CHECK (message.getText().isEmpty());

    // Another change, put back by its arrow: one undo step, and no changes since.
    screen.setFirstTrackVolume (0.8f);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
    mouse.moveTo (list.getRowPosition (0, true).getCentre());
    mouse.click (view.getPutBackPosition (0).getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 0; }));
    CHECK (phazite::describeUndo (phazite::findSong (context)).startsWith ("Undo Discard Changes in"));

    // The sections fold under their headings.
    screen.click (view.getHistorySection());
    CHECK (view.getHistoryList().getBounds().isEmpty());
    screen.click (view.getHistorySection());
    CHECK_FALSE (view.getHistoryList().getBounds().isEmpty());
}

TEST_CASE ("The branch picker switches branches, starts one from now named as typed, and renames the branch the song is on")
{
    using phazite::ui::BranchPicker;
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    screen.saveVersion ("First");
    screen.onVersion ({}, "version.newBranch"); // idea-2, the song on it
    const auto type = [] (BranchPicker& picker, const juce::String& text)
    {
        picker.getSearchField().setText (text);
        phazite::test::dispatchPendingMessages(); // a text field tells what changed in it after the change
    };

    // Create new branch first, as VS Code's, then the branch the song is on, then the others.
    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::pick);
        REQUIRE (picker.getNumRows() == 3);
        CHECK (picker.getNameForRow (0) == "Create new branch..., from the song as it is, with its changes");
        CHECK (picker.getNameForRow (1) == "idea-2, current");
        CHECK (picker.getNameForRow (2) == "main, First, now");

        // What is typed narrows the branches; main, switched to.
        type (picker, "mai");
        REQUIRE (picker.getNumRows() == 2);
        CHECK (picker.getNameForRow (0).startsWith ("Create new branch 'mai'"));
        picker.choose (1);
        phazite::test::dispatchPendingMessages();
        screen.waitForVersions();
    }

    CHECK (phazite::getCurrentBranch (context)->name == "main");

    // A new branch, named as typed, its space too.
    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::pick);
        type (picker, "Half time");
        REQUIRE (picker.getNumRows() == 1);
        picker.choose (0);
        phazite::test::dispatchPendingMessages();
        screen.waitForVersions();
    }

    CHECK (phazite::getCurrentBranch (context)->name == "Half time");
    CHECK (phazite::getBranches (context).size() == 3);
    CHECK_FALSE (screen.statusBarSays ("Half time"));
    CHECK (screen.getVersionsView().getBranchButton().getButtonText() == "Half time");

    // Listed and narrowed by its name as typed.
    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::pick);
        type (picker, "half t");
        REQUIRE (picker.getNumRows() == 2);
        CHECK (picker.getNameForRow (0).startsWith ("Create new branch 'half t'"));
        CHECK (picker.getNameForRow (1).startsWith ("Half time, current"));
    }

    // A name a branch has: that branch, and no new one of that name.
    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::pick);
        type (picker, "main");
        REQUIRE (picker.getNumRows() == 1);
        CHECK (picker.getNameForRow (0).startsWith ("main, "));
    }

    // Renamed: not to another branch's name.
    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::rename);
        CHECK (picker.getSearchField().getText() == "Half time");
        type (picker, "IDEA-2");
        CHECK (picker.getNameForRow (0).endsWith ("another branch has that name, not now"));
        type (picker, "Half time feel");
        picker.choose (0);
        phazite::test::dispatchPendingMessages();
    }

    CHECK (phazite::getCurrentBranch (context)->name == "Half time feel");
    CHECK (screen.getVersionsView().getBranchButton().getButtonText() == "Half time feel");
    CHECK_FALSE (phazite::renameBranch (context, phazite::getCurrentBranch (context)->id, "MAIN"));
}

TEST_CASE ("A new branch the picker can't make leaves the branch the song is on as it was, named as before")
{
    // Known bug 63: the picker renamed the current branch to the name typed even when no branch was made.
    using phazite::ui::BranchPicker;
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    screen.saveVersion ("First");
    REQUIRE (phazite::getCurrentBranch (context)->name == "main");

    // The record of the current branch can't be written: a folder where its file goes (with a file in it: Linux puts a
    // file in an empty folder's place).
    const auto current = phazite::getVersionsFolder (*phazite::findSong (context)).getChildFile ("current");
    REQUIRE (current.deleteFile());
    REQUIRE (current.createDirectory());
    REQUIRE (current.getChildFile ("In the way").replaceWithText ("in the way"));

    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::pick);
        picker.getSearchField().setText ("Chorus idea");
        phazite::test::dispatchPendingMessages(); // a text field tells what changed in it after the change

        REQUIRE (picker.getNameForRow (0).startsWith ("Create new branch 'Chorus idea'"));
        picker.choose (0);
        phazite::test::dispatchPendingMessages();
        screen.waitForVersions();
    }

    CHECK (phazite::getCurrentBranch (context)->name == "main");
    CHECK (phazite::getBranches (context).size() == 1);
    REQUIRE (current.deleteRecursively());
}

TEST_CASE ("Save Version waits for a change, and the field's placeholder names what a version would be called")
{
    Screen screen;
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    screen.saveVersion ("First");
    CHECK_FALSE (view.getSaveButton().isEnabled());
    CHECK (view.getMessageField().getTextToShowWhenEmpty().startsWith ("Name this version (Ctrl+Enter to save it on 'main')"));

    screen.setFirstTrackVolume (0.4f);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getSaveButton().isEnabled(); }));

    // Named once the changes are worked out, in the background.
    CHECK (
        phazite::test::dispatchMessagesUntil ([&view] { return view.getMessageField().getTextToShowWhenEmpty().startsWith ("Update "); }));
    CHECK (view.getMessageField().getTextToShowWhenEmpty().endsWith ("(Ctrl+Enter to save it on 'main')"));
}

TEST_CASE ("A click on a commit in the graph opens it, listing what it changed, and a line's arrow restores it from that commit")
{
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    screen.saveVersion ("First");
    screen.setFirstTrackVolume (0.4f);
    const auto quieter = screen.saveVersion ("Quieter");
    screen.setFirstTrackVolume (0.8f);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
    const auto rows = view.getNumHistoryRows(); // the uncommitted changes and three commits

    // A click on Quieter opens it: its line under it, as git names a commit's file.
    auto& history = view.getHistoryList();
    phazite::test::Mouse mouse (history);
    const auto row = view.getHistoryRow (quieter);
    REQUIRE (row == 1);
    mouse.click (history.getRowPosition (row, true).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (view.getUnfoldedVersion() == quieter);
    REQUIRE (
        phazite::test::dispatchMessagesUntil ([&view, rows] { return view.getNumHistoryRows() == rows + 1; })); // read in the background
    CHECK (view.describeHistoryRow (row).endsWith (", open"));
    CHECK (view.describeHistoryRow (row + 1).endsWith (", Modified: volume"));
    juce::ignoreUnused (view.createComponentSnapshot (view.getLocalBounds())); // its lines drawn through the row under it

    // Its arrow, under the pointer: the track as it was in Quieter, one undo step.
    mouse.moveTo (history.getRowPosition (row + 1, true).getCentre());
    REQUIRE_FALSE (view.getRestorePosition (row + 1).isEmpty());
    mouse.click (view.getRestorePosition (row + 1).getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 0; }));
    CHECK (phazite::describeUndo (phazite::findSong (context)).startsWith ("Undo Restore "));
    CHECK (phazite::describeUndo (phazite::findSong (context)).endsWith (" from \"Quieter\""));

    // Another click folds it.
    mouse.click (history.getRowPosition (row, true).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (view.getUnfoldedVersion().isEmpty());
    CHECK (view.getNumHistoryRows() == rows);
}

TEST_CASE ("The branch picker merges another branch in, and deletes one, asking first when a commit would go with it")
{
    using phazite::ui::BranchPicker;
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    screen.saveVersion ("First");
    screen.onVersion ({}, "version.newBranch"); // idea-2, the song on it
    screen.setFirstTrackVolume (0.4f);
    screen.saveVersion ("Quieter");
    screen.onBranch ("main", "version.switchBranch");
    REQUIRE (phazite::getCurrentBranch (context)->name == "main");

    // Merge Branch...: the other branches, each with what it would bring; the one picked listed to tick, then aborted.
    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::merge);
        REQUIRE (picker.getNumRows() == 1);
        CHECK (picker.getNameForRow (0).startsWith ("idea-2, 1 version to merge; last Quieter"));
        picker.choose (0);
        phazite::test::dispatchPendingMessages();
    }

    screen.waitForVersions(); // its songs read on the history's thread first (known bug 126)
    CHECK (view.getLines() == phazite::ui::VersionsView::Lines::merge);
    screen.click (view.getCancelButton());
    CHECK (view.getLines() == phazite::ui::VersionsView::Lines::changes);

    // Delete Branch...: asked first, as its commit would go with it; kept while the answer is no. Whether the song left on it
    // has changes is found out on the history's thread the first time it is asked (it says where it stands in the versions,
    // so it is a piece of its own, not the version's), as the picker lists it: in by the time it is asked here.
    for (const auto& branch : phazite::getBranches (context))
        phazite::describeBranchDeletion (context, branch.id);

    screen.waitForVersions();
    juce::String asked;

    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::remove);
        REQUIRE (picker.getNumRows() == 1);
        picker.askToDelete = [&asked] (juce::Component*, const juce::String& title, const juce::String& message, std::function<void()>)
        { asked = title + " " + message; };
        picker.choose (0);
        phazite::test::dispatchPendingMessages();
    }

    CHECK (asked.startsWith ("Delete the branch 'idea-2'? This also deletes 1 version that no other branch has."));
    CHECK (phazite::getBranches (context).size() == 2);

    // Yes: gone.
    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::remove);
        picker.askToDelete = [] (juce::Component*, const juce::String&, const juce::String&, std::function<void()> yes) { yes(); };
        picker.choose (0);
        phazite::test::dispatchPendingMessages();
    }

    CHECK (phazite::getBranches (context).size() == 1);
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*screen.registry.find ("version.deleteBranch")));
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*screen.registry.find ("version.mergeBranch")));

    // Recover Lost Versions...: the deleted branch, with when it went; picked, it is back as a branch.
    REQUIRE (phazite::CommandRegistry::isEnabled (*screen.registry.find ("version.recover")));

    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::recover);
        REQUIRE (picker.getNumRows() == 1);
        CHECK (picker.getNameForRow (0).startsWith ("Quieter, On idea-2, deleted just now"));
        picker.choose (0);
        phazite::test::dispatchPendingMessages();
    }

    CHECK (phazite::getBranches (context).size() == 2);
    CHECK (phazite::getBranches (context).back().name == "idea-2 (recovered)");
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*screen.registry.find ("version.recover")));
}

TEST_CASE ("Rename Version names the version the history selects anew in a picker, a note under its name")
{
    using phazite::ui::BranchPicker;
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    const auto first = screen.saveVersion ("First");
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*screen.registry.find ("version.editMessage"))); // none selected

    phazite::selectVersion (context, first);
    CHECK (phazite::CommandRegistry::isEnabled (*screen.registry.find ("version.editMessage")));

    {
        BranchPicker picker (screen.commands, context, BranchPicker::Mode::message);
        CHECK (picker.getSearchField().getText() == "First");
        picker.getSearchField().setText ("First idea\nDrums only");
        phazite::test::dispatchPendingMessages();
        REQUIRE (picker.getNumRows() == 1);
        picker.choose (0);
        phazite::test::dispatchPendingMessages();
    }

    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.describeHistoryRow (1).startsWith ("First idea, "); }));
    CHECK (view.describeHistoryRow (1).contains (". Drums only"));
    CHECK (phazite::getLastVersion (context)->id == first);
}

TEST_CASE ("The history lists the song as it was before Discard All Changes as an automatic save, above the version it was taken since, "
           "and its arrow restores it")
{
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    screen.saveVersion ("First");
    CHECK (view.getNumSnapshots() == 0);
    const auto rows = view.getNumHistoryRows(); // the changes' row and the versions'
    REQUIRE (view.describeHistoryRow (1).startsWith ("First, "));

    // A change discarded: kept first.
    screen.setFirstTrackVolume (0.4f);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
    REQUIRE (screen.registry.invoke ("version.discardAll"));
    screen.waitForVersions();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumSnapshots() == 1; }));
    CHECK (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 0; }));
    CHECK (view.describeSnapshot (0).startsWith ("Automatic save, Before Discard All Changes, now, on main"));

    // One alone is a row of its own, in no group, between the changes' row and the version it was taken since.
    CHECK (view.getNumHistoryRows() == rows + 1);
    CHECK (view.getSnapshotGroupRow (0) < 0);
    const auto row = view.getSnapshotRow (0);
    REQUIRE (row == 1);
    CHECK (view.describeHistoryRow (row) == view.describeSnapshot (0));
    CHECK (view.describeHistoryRow (row + 1).startsWith ("First, "));
    CHECK (view.getHistoryRow (phazite::getLastVersion (context)->id) == row + 1);

    // Its arrow under the pointer brings the change back, one undo step; a click elsewhere on its row only selects it.
    auto& list = view.getHistoryList();
    phazite::test::Mouse mouse (list);
    mouse.moveTo (list.getRowPosition (row, true).getCentre());
    REQUIRE_FALSE (view.getSnapshotRestorePosition (row).isEmpty());
    CHECK (view.getSnapshotRestorePosition (row + 1).isEmpty());               // a version's row has none
    juce::ignoreUnused (view.createComponentSnapshot (view.getLocalBounds())); // its row drawn, lit
    CHECK_FALSE (view.getSnapshotRestorePosition (row).contains (list.getRowPosition (row, true).getCentre()));
    mouse.click (list.getRowPosition (row, true).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (view.getNumChanges() == 0);
    CHECK (phazite::getSelectedSnapshot (context) != 0);
    CHECK (phazite::getSelectedVersion (context).isEmpty());
    CHECK (phazite::CommandRegistry::isEnabled (*screen.registry.find ("version.restoreSnapshot")));

    mouse.click (view.getSnapshotRestorePosition (row).getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
    CHECK (phazite::describeUndo (phazite::findSong (context)).startsWith ("Undo Restore the Automatic Save of "));

    // A version's row selected: no automatic save is, so its command is greyed.
    mouse.click (list.getRowPosition (view.getHistoryRow (phazite::getLastVersion (context)->id), true).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getSelectedSnapshot (context) == 0);
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*screen.registry.find ("version.restoreSnapshot")));
}

TEST_CASE ("An automatic save stays selected as its row moves, gives the selection to its group as it folds into one, and loses it "
           "as Show Automatic Saves hides it")
{
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    const auto first = screen.saveVersion ("First");
    auto& list = view.getHistoryList();
    phazite::test::Mouse mouse (list);
    const auto* restore = screen.registry.find ("version.restoreSnapshot");

    const auto takeOne = [&] (float volume)
    {
        const auto taken = view.getNumSnapshots();
        screen.setFirstTrackVolume (volume);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
        REQUIRE (screen.registry.invoke ("version.discardAll"));
        screen.waitForVersions();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&view, taken] { return view.getNumSnapshots() == taken + 1; }));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 0; }));
    };

    // One, alone and selected; then a version saved above it: its row moves down, and it stays the one selected.
    takeOne (0.4f);
    REQUIRE (view.getSnapshotRow (0) == 1);
    mouse.click (list.getRowPosition (1, true).getCentre());
    phazite::test::dispatchPendingMessages();
    const auto selected = phazite::getSelectedSnapshot (context);
    REQUIRE (selected != 0);
    screen.setFirstTrackVolume (0.5f);
    const auto second = screen.saveVersion ("Second");
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view, second] { return view.getHistoryRow (second) == 1; }));
    CHECK (view.getSnapshotRow (0) == 2);
    CHECK (list.getSelectedRow() == 2);
    CHECK (phazite::getSelectedSnapshot (context) == selected);
    CHECK (phazite::CommandRegistry::isEnabled (*restore));

    // A version selected from elsewhere (as the bar of a version open does) takes the selection from it, at once for its
    // command and in the list as the view next looks.
    phazite::selectVersion (context, first);
    CHECK (phazite::getSelectedSnapshot (context) == 0);
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*restore));
    view.showAutomaticSavesChanged(); // the view reads the model again
    CHECK (list.getSelectedRow() == view.getHistoryRow (first));

    // Selected again, and another taken since "Second", alone above it: its row moves down again, selected still.
    mouse.click (list.getRowPosition (view.getSnapshotRow (0), true).getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getSelectedSnapshot (context) == selected);
    takeOne (0.3f);
    REQUIRE (view.getSnapshotRow (0) == 1);
    CHECK (view.getSnapshotRow (1) == 3);
    CHECK (list.getSelectedRow() == 3);
    CHECK (phazite::getSelectedSnapshot (context) == selected);

    // The new one selected, and one more taken beside it: the two fold into a group, whose row is selected in its place, and
    // nothing out of sight can be restored.
    mouse.click (list.getRowPosition (1, true).getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getSelectedSnapshot (context) != 0);
    REQUIRE (phazite::getSelectedSnapshot (context) != selected);
    takeOne (0.2f);
    REQUIRE (view.getSnapshotGroupRow (1) == 1);
    CHECK (view.getSnapshotRow (1) < 0);
    CHECK (list.getSelectedRow() == 1);
    CHECK (phazite::getSelectedSnapshot (context) == 0);
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*restore));

    // The one alone selected again, and all of them hidden: the selection goes to the changes' row, its command greyed.
    const auto alone = view.getSnapshotRow (2);
    REQUIRE (alone > 0);
    mouse.click (list.getRowPosition (alone, true).getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getSelectedSnapshot (context) == selected);
    REQUIRE (screen.registry.invoke ("version.showAutomatic"));
    CHECK (phazite::getSelectedSnapshot (context) == 0);
    CHECK (phazite::getSelectedVersion (context).isEmpty());
    CHECK (list.getSelectedRow() == 0); // its row's number still names a row (the project's "First version"), so one stays selected
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*restore));
    REQUIRE (screen.registry.invoke ("version.showAutomatic")); // on again, as the settings had it
}

TEST_CASE ("The automatic saves between two versions fold into one row of the history, which a click unfolds, and Show Automatic "
           "Saves hides them all")
{
    Screen screen;
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    const auto first = screen.saveVersion ("First");
    const auto rows = view.getNumHistoryRows();

    // Two changes, each discarded: two automatic saves since "First".
    for (const auto volume : { 0.4f, 0.3f })
    {
        const auto taken = view.getNumSnapshots();
        screen.setFirstTrackVolume (volume);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
        REQUIRE (screen.registry.invoke ("version.discardAll"));
        screen.waitForVersions();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&view, taken] { return view.getNumSnapshots() == taken + 1; }));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 0; }));
    }

    // Folded: one row for both, above the version they were taken since.
    REQUIRE (view.getNumHistoryRows() == rows + 1);
    CHECK (view.describeHistoryRow (1).startsWith ("2 automatic saves, now"));
    CHECK_FALSE (view.describeHistoryRow (1).endsWith (", open"));
    CHECK (view.getSnapshotGroupRow (0) == 1);
    CHECK (view.getSnapshotGroupRow (1) == 1);
    CHECK (view.getSnapshotRow (0) < 0);
    CHECK (view.getHistoryRow (first) == 2);

    // A click unfolds it: a row each under it, newest first, the group's row still selected; no menu for the group's row.
    auto& list = view.getHistoryList();
    phazite::test::Mouse mouse (list);
    mouse.click (list.getRowPosition (1, true).getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (view.getNumHistoryRows() == rows + 3);
    CHECK (view.describeHistoryRow (1).endsWith (", open"));
    CHECK (view.getSnapshotRow (0) == 2);
    CHECK (view.getSnapshotRow (1) == 3);
    CHECK (view.describeHistoryRow (2) == view.describeSnapshot (0));
    CHECK (view.getHistoryRow (first) == 4);
    CHECK (list.getSelectedRow() == 1);
    CHECK (view.makeHistoryMenu (1).getNumItems() == 0);
    CHECK (view.makeHistoryMenu (2).getNumItems() == 1);                       // Restore This Automatic Save
    juce::ignoreUnused (view.createComponentSnapshot (view.getLocalBounds())); // its rows drawn

    // A version saved since: the group is between the two versions now, unfolded as it was, its row selected still.
    screen.setFirstTrackVolume (0.2f);
    const auto second = screen.saveVersion ("Second");
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view, second] { return view.getHistoryRow (second) == 1; }));
    CHECK (view.getSnapshotGroupRow (0) == 2);
    CHECK (view.getSnapshotRow (0) == 3);
    CHECK (view.getHistoryRow (first) == 5);
    CHECK (list.getSelectedRow() == 2);

    // Return folds it again, as a click does.
    list.keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (view.getNumHistoryRows() == rows + 2);
    CHECK (view.getSnapshotRow (0) < 0);
    CHECK (view.getHistoryRow (first) == 3);

    // Show Automatic Saves off: the versions alone, and the settings keep it; on again, they are back.
    REQUIRE (screen.registry.find ("version.showAutomatic")->isTicked());
    REQUIRE (screen.registry.invoke ("version.showAutomatic"));
    CHECK_FALSE (screen.services.settings.get (phazite::Settings::versionShowAutomatic));
    CHECK_FALSE (screen.registry.find ("version.showAutomatic")->isTicked());
    CHECK (view.getNumHistoryRows() == rows + 1);
    CHECK (view.getSnapshotGroupRow (0) < 0);
    CHECK (view.getNumSnapshots() == 2);
    CHECK (view.getHistoryRow (first) == 2);

    REQUIRE (screen.registry.invoke ("version.showAutomatic"));
    CHECK (screen.services.settings.get (phazite::Settings::versionShowAutomatic));
    CHECK (view.getSnapshotGroupRow (0) == 2);
}

TEST_CASE ("Undo History lists the song's steps newest first, folded at first, and a click on one goes back or forth to it")
{
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    const auto before = (int) phazite::getUndoHistory (context).steps.size();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view, before] { return view.getNumUndoRows() == before + 3; }));

    // Newest first, the song at the newest, and under the oldest, the song before them all.
    CHECK (view.getUndoHistorySection().isVisible());
    CHECK_FALSE (view.getUndoHistorySection().getToggleState());
    CHECK (view.getUndoHistoryList().getBounds().isEmpty());
    CHECK (view.getUndoNowRow() == 0);
    CHECK (view.describeUndoRow (0).endsWith (", now"));
    CHECK (view.describeUndoRow (view.getNumUndoRows() - 1) == "Before these steps");

    // Opened, a click on the second row undoes the newest step, which stays listed, undone.
    screen.click (view.getUndoHistorySection());
    auto& list = view.getUndoHistoryList();
    REQUIRE_FALSE (list.getBounds().isEmpty());
    const auto tracks = phazite::getPlaylistRows (context).size();
    phazite::test::Mouse mouse (list);
    mouse.click (list.getRowPosition (1, true).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getPlaylistRows (context).size() == tracks - 1);
    CHECK (view.getUndoNowRow() == 1);
    CHECK (view.describeUndoRow (0).endsWith (", undone"));
    CHECK (view.describeUndoRow (1).endsWith (", now"));
    CHECK (list.isRowSelected (1));
    juce::ignoreUnused (view.createComponentSnapshot (view.getLocalBounds())); // its rows drawn

    // The top row redoes it.
    mouse.pause();
    mouse.click (list.getRowPosition (0, true).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getPlaylistRows (context).size() == tracks);
    CHECK (view.getUndoNowRow() == 0);
}

TEST_CASE ("A double-click on a version opens it live, with no bounce, the bar and the transport bar say so, and Back to Now "
           "brings the song back")
{
    Screen screen;
    auto& context = screen.session.getContext();
    screen.click (screen.getBar().getButton (LeftView::versions));
    REQUIRE (screen.registry.invoke ("track.add")); // a new project starts with none
    const auto track = phazite::getTrackIDs (*phazite::findSong (context)).front();
    REQUIRE (
        phazite::test::addMidiClip (*phazite::findSong (context), track, { phazite::test::at (0.0), phazite::test::at (4.0) }).isValid());
    screen.setFirstTrackVolume (0.5f);
    const auto first = screen.saveVersion ("First");
    screen.setFirstTrackVolume (0.3f); // a change since, which stays
    const auto nowState = phazite::test::copyWholeSong (*phazite::findSong (context));

    auto& view = screen.getVersionsView();
    const auto doubleClick = [&view] (int row)
    {
        REQUIRE (row >= 0);
        phazite::test::Mouse mouse (view.getHistoryList());
        mouse.doubleClick (view.getHistoryList().getRowPosition (row, true).getCentre());
        phazite::test::dispatchPendingMessages();
    };

    const auto readout = [&screen]
    {
        for (auto* label : phazite::test::findAll<juce::Label> (screen.shell))
            if (label->getTitle() == "Hearing" && label->isVisible())
                return label->getText();

        return juce::String();
    };

    // Its right-click menu has Open Version first, and Hear It greyed with why (no bounce).
    const auto menu = view.makeHistoryMenu (view.getHistoryRow (first));
    REQUIRE (menu.getNumItems() > 0);
    {
        juce::PopupMenu::MenuItemIterator items (menu);
        REQUIRE (items.next());
        CHECK (items.getItem().text.startsWith ("Open Version"));
    }

    // Opened: no bounce, nothing bounced; the branch as it was; the bar, the row's mark and the transport bar's readout.
    const auto branchBefore = phazite::getCurrentBranch (context)->id;
    doubleClick (view.getHistoryRow (first));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&context, &first] { return phazite::getOpenVersion (context) == first; }));
    CHECK_FALSE (phazite::getBounceProgress (context, first).has_value());
    CHECK (phazite::getHeardVersion (context).isEmpty());
    CHECK (phazite::getCurrentBranch (context)->id == branchBefore);
    CHECK (view.getOpenBarText().startsWith ("Looking at \"First\""));
    CHECK (view.getBackToNowButton().isShowing());
    CHECK (view.getBranchHereButton().isShowing());
    CHECK (readout().startsWith ("Looking at \"First\""));
    CHECK_FALSE (screen.statusBarSays ("Looking at")); // the transport bar's readout says it
    CHECK (phazite::getVolume (context, track).getValue() == doctest::Approx (0.5f));

    // Back to Now, by its button: the song as it was, the bar gone.
    screen.click (view.getBackToNowButton());
    CHECK (phazite::getOpenVersion (context).isEmpty());
    CHECK (phazite::test::copyWholeSong (*phazite::findSong (context)).isEquivalentTo (nowState));
    CHECK (view.getOpenBarText().isEmpty());
    CHECK (readout().isEmpty());

    // Escape, while the view has the keys, goes back too.
    doubleClick (view.getHistoryRow (first));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&context, &first] { return phazite::getOpenVersion (context) == first; }));
    view.grabKeyboardFocus();
    CHECK (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (phazite::getOpenVersion (context).isEmpty());
    CHECK (phazite::test::copyWholeSong (*phazite::findSong (context)).isEquivalentTo (nowState));

    // Hear It is greyed without a bounce, and says why.
    phazite::selectVersion (context, first);
    const auto* hear = screen.registry.find ("version.hear");
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*hear));
    CHECK (phazite::getCurrentName (*hear) == "Hear It (No bounce: Open Version plays it live)");
    phazite::stopAndReturn (*phazite::findSong (context));
}

TEST_CASE ("While a first save copies the versions, the Versions view says the project is being saved, not a version")
{
    // A reviewer, of known bug 169's fix: the copy made the view say "Committing..." (now "Saving the version...") with nothing saved.
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("view.versions"));
    REQUIRE (phazite::test::waitForVersionHistory (context));
    auto& view = screen.getVersionsView();
    auto* history = phazite::getVersionHistory (context);
    REQUIRE (history != nullptr);

    std::atomic<bool> letGo { false };
    std::optional<juce::Result> copied;
    const juce::ScopeGuard alwaysLetGo { [&letGo] { letGo = true; } };
    history->copyFolder (
        [&letGo] (const auto&)
        {
            while (! letGo.load())
                juce::Thread::sleep (1);

            return juce::Result::ok();
        },
        [&copied] (const juce::Result& result) { copied = result; });

    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getSaveButton().getButtonText() == "Saving the project..."; }));
    CHECK_FALSE (view.getSaveButton().isEnabled());

    letGo = true;
    REQUIRE (phazite::test::dispatchMessagesUntil ([&copied] { return copied.has_value(); }));
    history->endFolderCopy();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getSaveButton().getButtonText() == "Save Version"; }));
}

TEST_CASE ("No command says commit or checkout where the user reads it, and the commands of staging and checking out are gone")
{
    // The cut to versions (docs/design/versions-cut.md): plain words, git's kept only as search words.
    Screen screen;

    for (const auto* command : screen.registry.getAll())
    {
        INFO (command->id.toStdString());

        for (const auto& text : { command->name, command->category, command->description })
            for (const auto* word :
                 { "commit", "checkout", "check out", "checked out", "staged", "stage ", "working tree", "detached", "source control" })
                CHECK_FALSE (text.containsIgnoreCase (word));

        if (command->id.startsWith ("version."))
            CHECK (command->category == "Versions");
    }

    for (const auto* gone : { "version.stage", "version.unstage", "version.stageAll", "version.unstageAll", "version.checkout",
                              "version.backToBranch", "version.undoCommit" })
        CHECK (screen.registry.find (gone) == nullptr);

    // Git's words still find them, as search words.
    for (const auto* id : { "version.save", "version.switchBranch", "version.undoLast" })
    {
        const auto* command = screen.registry.find (id);
        REQUIRE (command != nullptr);
        CHECK (command->synonyms.joinIntoString (" ").containsIgnoreCase (juce::String (id) == "version.switchBranch" ? "checkout"
                                                                                                                      : "commit"));
    }
}

TEST_CASE ("The Versions view reads nothing while it is hidden and the versions change, and shows them as it shows again")
{
    // The threading audit, 2026-11-20: it read the whole history (every version, every automatic save, the changes, the room)
    // and made its rows again at each change of the versions, a few times a second while the song was edited, though it is
    // usually hidden. The Versions icon's badge reads the model itself.
    Screen screen;
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    screen.saveVersion ("First");
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 0; }));

    // Another view in the left panel: the edits change the versions, and the badge counts the change, but the view reads
    // nothing.
    REQUIRE (screen.registry.invoke ("view.browser"));
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (view.isShowing());

    for (int i = 0; i < 100; ++i)
    {
        screen.setFirstTrackVolume (0.3f + 0.005f * (float) i);
        phazite::test::dispatchPendingMessages();
    }

    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getBar().getVersionsBadge() == 1; }));
    screen.waitForVersions();
    CHECK (view.getNumChanges() == 0);

    // Shown again, it shows the change, as it would have.
    REQUIRE (screen.registry.invoke ("view.versions"));
    phazite::test::dispatchPendingMessages();
    REQUIRE (view.isShowing());
    CHECK (view.getNumChanges() == 1);
    CHECK (view.describeChange (0).endsWith (": volume"));
    CHECK (view.getChangesSection().getDescription() == "1");
}

TEST_CASE ("Show Automatic Saves switched off while the Versions view is hidden leaves no automatic save selected")
{
    // The review of the threading audit's fix, 2026-11-20: the view took the selection from an automatic save as it read the
    // model, which a hidden view no longer does, so Restore This Automatic Save stayed there for a row nobody saw.
    Screen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    screen.saveVersion ("First");
    screen.setFirstTrackVolume (0.4f);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
    REQUIRE (screen.registry.invoke ("version.discardAll"));
    screen.waitForVersions();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumSnapshots() == 1; }));

    auto& list = view.getHistoryList();
    phazite::test::Mouse mouse (list);
    mouse.click (list.getRowPosition (view.getSnapshotRow (0), true).getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getSelectedSnapshot (context) != 0);
    const auto* restore = screen.registry.find ("version.restoreSnapshot");
    REQUIRE (phazite::CommandRegistry::isEnabled (*restore));

    // The browser in the left panel, and the automatic saves switched off from the command search.
    REQUIRE (screen.registry.invoke ("view.browser"));
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (view.isShowing());
    REQUIRE (screen.registry.invoke ("version.showAutomatic"));
    CHECK (phazite::getSelectedSnapshot (context) == 0);
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*restore));
    REQUIRE (screen.registry.invoke ("version.showAutomatic")); // on again, as the settings had it
}

TEST_CASE ("The Versions view lays out and paints nothing when what it would show is what it shows")
{
    Screen screen;
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    screen.saveVersion ("First");
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 0 && view.getNumHistoryRows() == 3; }));
    screen.waitForVersions();
    phazite::test::dispatchPendingMessages();

    // Asked again with nothing changed (the setting it follows told it as it was): the same description, nothing laid out or
    // repainted in it.
    const auto inWindow = [&screen, &view] { return screen.window.getLocalArea (&view, view.getLocalBounds()); };
    const auto shown = view.getShownDescription();
    const auto layouts = view.getNumLayouts();
    juce::ignoreUnused (screen.window.takeRepaintedArea());
    view.showAutomaticSavesChanged();
    CHECK (view.getShownDescription() == shown);
    CHECK (view.getNumLayouts() == layouts);
    CHECK_FALSE (screen.window.takeRepaintedArea().intersectsRectangle (inWindow()));

    // A change to show: laid out and repainted.
    screen.setFirstTrackVolume (0.4f);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumChanges() == 1; }));
    CHECK (view.getNumLayouts() > layouts);
    CHECK (screen.window.takeRepaintedArea().intersectsRectangle (inWindow()));
}

TEST_CASE ("The history's times are drawn again as they come to read otherwise, looked at once a minute, and not otherwise")
{
    // They read the computer's time of day (juce::Time::getCurrentTime()), which no test clock holds: the look the displays'
    // ticker makes is asked here with other times.
    Screen screen;
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&view] { return view.getNumHistoryRows() == 2; })); // the changes, the first version
    phazite::test::dispatchPendingMessages();
    auto& history = view.getHistoryList();
    const auto historyRepainted = [&screen, &history]
    { return screen.window.takeRepaintedArea().intersectsRectangle (screen.window.getLocalArea (&history, history.getLocalBounds())); };
    const auto now = juce::Time::getCurrentTime();
    juce::ignoreUnused (screen.window.takeRepaintedArea());

    // Two minutes on, the first version's "now" reads "2 min": drawn again, once.
    CHECK (view.showTimesAt (now + juce::RelativeTime::minutes (2)));
    CHECK (historyRepainted());
    CHECK_FALSE (view.showTimesAt (now + juce::RelativeTime::minutes (2)));
    CHECK_FALSE (historyRepainted());

    // Two hours on, "2 h"; a minute later still "2 h": looked at, nothing drawn.
    CHECK (view.showTimesAt (now + juce::RelativeTime::hours (2)));
    CHECK (historyRepainted());
    CHECK_FALSE (view.showTimesAt (now + juce::RelativeTime::hours (2) + juce::RelativeTime::minutes (1)));
    CHECK_FALSE (historyRepainted());
}

TEST_CASE ("The colours the Versions view works out follow a theme switch while what it shows stays the same")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    Screen screen;
    REQUIRE (screen.registry.invoke ("view.versions"));
    auto& view = screen.getVersionsView();
    auto& field = view.getMessageField();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&field] { return field.getTextToShowWhenEmpty().isNotEmpty(); }));
    phazite::test::dispatchPendingMessages();
    REQUIRE (field.isShowing());
    REQUIRE (field.isEmpty());
    const auto shown = view.getShownDescription();
    const auto layouts = view.getNumLayouts();

    // The prompt's colour as the field paints it: its pixel that stands out most from its background (the colour most of it is).
    const auto paintedPrompt = [&field]
    {
        const auto image = phazite::test::paintComponent (field);
        const auto inside = image.getBounds().reduced (3);
        std::map<juce::uint32, int> counts;

        for (int y = inside.getY(); y < inside.getBottom(); ++y)
            for (int x = inside.getX(); x < inside.getRight(); ++x)
                ++counts[image.getPixelAt (x, y).getARGB()];

        const auto background = juce::Colour (
            std::max_element (counts.begin(), counts.end(), [] (const auto& a, const auto& b) { return a.second < b.second; })->first);
        auto text = background;

        for (const auto& [argb, count] : counts)
            if (phazite::ui::getContrastRatio (juce::Colour (argb), background) > phazite::ui::getContrastRatio (text, background))
                text = juce::Colour (argb);

        return text;
    };

    const auto distance = [] (juce::Colour a, juce::Colour b)
    {
        return std::abs ((int) a.getRed() - (int) b.getRed()) + std::abs ((int) a.getGreen() - (int) b.getGreen())
               + std::abs ((int) a.getBlue() - (int) b.getBlue());
    };

    // Each theme in turn, the view told of it alone (as a look and feel set on it tells it): the prompt in the theme's muted
    // text, nearer it than the last theme's, nothing laid out, the description as it was.
    auto previous = lookAndFeel.getPalette().textMuted;

    for (const auto theme : { phazite::ui::ThemeName::light, phazite::ui::ThemeName::dark })
    {
        CAPTURE (static_cast<int> (theme));
        lookAndFeel.setTheme (theme);
        view.sendLookAndFeelChange();
        const auto muted = lookAndFeel.getPalette().textMuted;
        REQUIRE (muted != previous);
        const auto prompt = paintedPrompt();
        CAPTURE (prompt.toDisplayString (false).toStdString());
        CHECK (distance (prompt, muted) < distance (prompt, previous));
        CHECK (view.getShownDescription() == shown);
        CHECK (view.getNumLayouts() == layouts);
        previous = muted;
    }
}

TEST_CASE ("The settings' icon has the face of the views' icons above it: their wash under the pointer and while held, their focus "
           "outline")
{
    // It drew a hover box of its own, the same held down, and no focus outline though Tab reaches it (an icon tab behind:
    // ui::paintTab()).
    Screen screen;
    auto& bar = screen.getBar();
    auto& settings = bar.getSettingsButton();
    auto& browser = bar.getButton (LeftView::project); // not in front: the browser shows
    REQUIRE_FALSE (browser.getToggleState());
    REQUIRE (settings.getWidth() == browser.getWidth());
    REQUIRE (settings.getHeight() == browser.getHeight());

    const auto paint = [] (juce::Button& button, juce::Button::ButtonState state)
    {
        button.setState (state);
        auto image = button.createComponentSnapshot (button.getLocalBounds());
        button.setState (juce::Button::buttonNormal);
        return image;
    };

    // The wash: a pixel near the box's corner, away from both icons, the same in both under the pointer and held down.
    const juce::Point<int> corner { (settings.getWidth() - (int) phazite::ui::Shell::activityBoxSize) / 2 + 3,
                                    (settings.getHeight() - (int) phazite::ui::Shell::activityBoxSize) / 2 + 3 };

    for (const auto state : { juce::Button::buttonOver, juce::Button::buttonDown })
    {
        CAPTURE (static_cast<int> (state));
        const auto washed = paint (settings, state).getPixelAt (corner.x, corner.y);
        CHECK (washed == paint (browser, state).getPixelAt (corner.x, corner.y));
        CHECK (washed != paint (settings, juce::Button::buttonNormal).getPixelAt (corner.x, corner.y));
    }

    CHECK (paint (settings, juce::Button::buttonOver).getPixelAt (corner.x, corner.y)
           != paint (settings, juce::Button::buttonDown).getPixelAt (corner.x, corner.y));

    const auto rest = paint (settings, juce::Button::buttonNormal);
    phazite::ui::setShownFocused (settings);
    phazite::ui::setShownFocused (browser);
    const auto focused = paint (settings, juce::Button::buttonNormal);
    const auto edge = juce::Point<int> (settings.getWidth() / 2, (settings.getHeight() - (int) phazite::ui::Shell::activityBoxSize) / 2);
    CHECK (focused.getPixelAt (edge.x, edge.y) != rest.getPixelAt (edge.x, edge.y));
    CHECK (focused.getPixelAt (edge.x, edge.y) == paint (browser, juce::Button::buttonNormal).getPixelAt (edge.x, edge.y));
}
