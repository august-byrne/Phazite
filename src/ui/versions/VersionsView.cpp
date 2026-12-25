// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VersionsView.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <utility>

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-versions.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::versions::versionsView;
namespace shared = ::phazite::text::ui::versions::shared;
namespace units = ::phazite::text::units;

namespace
{
    ChangeKind getKind (const VersionChange& change)
    {
        return change.kind == VersionChange::Kind::added     ? ChangeKind::added
               : change.kind == VersionChange::Kind::removed ? ChangeKind::removed
                                                             : ChangeKind::changed;
    }

    // A line's letter: A added, M modified, D deleted (C, a merge's conflict, is drawn on its own).
    juce::String getLetter (const VersionChange& change)
    {
        return change.kind == VersionChange::Kind::added     ? juce::String (words::letters::added)
               : change.kind == VersionChange::Kind::removed ? juce::String (words::letters::deleted)
                                                             : juce::String (words::letters::modified);
    }

    // A line as screen readers say it: "Bass, Modified: volume", "Keys, Added", "Lead, Deleted".
    juce::String describeChangeLine (const VersionChange& change)
    {
        const juce::String status = change.kind == VersionChange::Kind::added     ? words::statuses::added
                                    : change.kind == VersionChange::Kind::removed ? words::statuses::deleted
                                                                                  : words::statuses::modified;
        return change.what.isEmpty() ? juce::String (words::lines::named (change.name, status))
                                     : juce::String (words::lines::namedWhat (change.name, status, change.what));
    }

    // What a line says, with one more thing said of it after a comma, or a sentence after it.
    juce::String withClause (const juce::String& said, const juce::String& more)
    {
        return shared::clause (said, more);
    }

    juce::String withSentence (const juce::String& said, const juce::String& more)
    {
        return shared::sentence (said, more);
    }

    // A conflict's value, by whose it is: as before either branch changed it, this branch's, or the other's.
    juce::String describeValue (const ClashInfo& clash, int value)
    {
        const juce::String whose[] = { words::lines::before, words::lines::thisBranch, clash.otherBranch };
        return words::lines::valueOf (whose[value], clash.values[value]);
    }

    ThemeName getThemeOf (const juce::Component& component)
    {
        if (const auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel()))
            return lookAndFeel->getTheme();

        return ThemeName::dark;
    }

    // A row's name and what it says of it, side by side, the name struck through for what was deleted.
    void drawLine (juce::Graphics& g, juce::Rectangle<int> area, juce::Colour nameColour, juce::Colour whatColour, const juce::String& name,
                   const juce::String& what, bool struckThrough = false)
    {
        g.setColour (nameColour);
        g.setFont (juce::FontOptions (TextSize::body));
        const auto nameWidth =
            juce::jmin (area.getWidth(), juce::roundToInt (juce::TextLayout::getStringWidth (g.getCurrentFont(), name)) + Space::s);
        const auto nameArea = area.removeFromLeft (nameWidth);
        g.drawText (name, nameArea, juce::Justification::centredLeft, true);

        if (struckThrough)
            g.fillRect (juce::Rectangle<float> ((float) nameArea.getX(), (float) nameArea.getCentreY(),
                                                (float) nameWidth - (float) Space::s, History::strikethroughThickness));

        g.setColour (whatColour);
        g.setFont (juce::FontOptions (TextSize::small));
        g.drawText (what, area, juce::Justification::centredLeft, true);
    }

    void drawLetter (juce::Graphics& g, juce::Rectangle<int>& area, const juce::String& letter, juce::Colour colour)
    {
        g.setColour (colour);
        g.setFont (juce::FontOptions (History::letterSize, juce::Font::bold));
        g.drawText (letter, area.removeFromRight (History::letterWidth), juce::Justification::centred, false);
    }

    // A change's row in its list, which is as wide as the panel: from its icon's column, one level into its group, to its
    // letter's end, inside the row's inset (VS Code's Source Control, SideBar).
    juce::Rectangle<int> getRowContent (int width, int height)
    {
        return juce::Rectangle<int> (width, height).withTrimmedLeft (History::rowIcon).withTrimmedRight (Space::s);
    }

    // A group of automatic saves, as its row says it: "6 automatic saves".
    juce::String describeAutomaticSaves (int count)
    {
        return words::automaticSaves (count);
    }

    // The column of a row's icon, where a chevron would be, and the gap after it.
    juce::Rectangle<float> takeIconColumn (juce::Rectangle<int>& area, float iconSize)
    {
        const auto column = area.removeFromLeft (SideBar::chevronSize).toFloat().withSizeKeepingCentre (iconSize, iconSize);
        area.removeFromLeft (SideBar::gap);
        return column;
    }

} // namespace

juce::String VersionsView::describeWhen (juce::Time saved, juce::Time now)
{
    const auto elapsed = now - saved;

    if (elapsed.inMinutes() < 1.0)
        return words::saved::now;

    if (elapsed.inMinutes() < 60.0)
        return units::minutes ((int) elapsed.inMinutes());

    if (elapsed.inHours() < 24.0)
        return units::hours ((int) elapsed.inHours());

    if (elapsed.inDays() < 7.0)
        return saved.getWeekdayName (true);

    return saved.getYear() != now.getYear() ? words::saved::otherYear (saved.getDayOfMonth(), saved.getMonthName (true), saved.getYear())
                                            : words::saved::thisYear (saved.getDayOfMonth(), saved.getMonthName (true));
}

//==============================================================================
// The version's name and note: Enter starts a new line, Ctrl+Enter saves the version, as in VS Code.
class VersionsView::MessageField : public juce::TextEditor
{
public:
    std::function<void()> onSave;

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::commandModifier, 0) && onSave != nullptr)
        {
            onSave();
            return true;
        }

        return juce::TextEditor::keyPressed (key);
    }
};

//==============================================================================
// The branch the song is on, as VS Code's status bar names it: its icon and name in its color, and a chevron; a click opens
// the branch picker.
class VersionsView::BranchButton : public juce::Button
{
public:
    BranchButton()
        : juce::Button (words::branchTitle)
    {
        setButtonIntent (*this, ButtonIntent::open); // the branch picker
        setTitle (words::branchTitle);
    }

    void setBranch (const juce::String& name, juce::Colour newColour)
    {
        setButtonText (name);
        colour = newColour;
        repaint();
    }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        const auto& p = getPalette (*this);

        if (isHighlighted || isDown)
        {
            g.setColour (isDown ? p.selected : p.hover);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), cornerRadius);
        }

        // Its icon where a first level's chevron is (it sits in the row's inset).
        auto area = getLocalBounds().withTrimmedLeft (SideBar::rowChevron - (int) ListRow::inset).withTrimmedRight (Space::xs);
        const auto iconArea = [&area]
        {
            return area.removeFromLeft ((int) History::rowIconSize)
                .toFloat()
                .withSizeKeepingCentre (History::rowIconSize, History::rowIconSize);
        };

        // Its icon, its name, and the chevron right after the name.
        icon.draw (g, iconArea(), colour);
        area.removeFromLeft (Space::xs);
        g.setColour (colour);
        g.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
        const auto nameWidth =
            juce::jmin (area.getWidth() - (int) History::rowIconSize,
                        juce::roundToInt (juce::TextLayout::getStringWidth (g.getCurrentFont(), getButtonText())) + Space::xs);
        g.drawText (getButtonText(), area.removeFromLeft (nameWidth), juce::Justification::centredLeft, true);
        chevron.draw (g, iconArea(), p.textMuted);
    }

private:
    juce::Colour colour;
    TintedIcon icon { Icon::branch }, chevron { Icon::expanded };
};

//==============================================================================
// A list of lines: the changes, each to discard, a click selecting a line's track; a merge's lines, what it will take; or a
// merge's conflicts, a click choosing a value.
class VersionsView::ChangesModel : public juce::ListBoxModel
{
public:
    explicit ChangesModel (VersionsView& v)
        : view (v)
    {
    }

    int getNumRows() override { return view.getNumChanges(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()))
            return;

        const auto& p = getPalette (view);
        const auto theme = getThemeOf (view);
        drawListRow (g, view, juce::Rectangle<int> (width, height).toFloat(), selected, row == view.changesHover->row);
        auto area = getRowContent (width, height);

        if (view.shown.lines == Lines::merge)
        {
            // Its icon, its letter, and a word where it conflicts with this branch's change.
            const auto& line = view.shown.mergeLines[(size_t) row];
            const auto colour = getChangeColour (getKind (line.change), theme);
            auto& icon = line.change.isSong ? view.songIcon : line.change.isMaster ? view.masterIcon : view.trackIcon;
            icon.draw (g, takeIconColumn (area, History::rowIconSize), p.textMuted);
            drawLetter (g, area, getLetter (line.change), colour);

            if (line.clashes)
            {
                g.setColour (p.warning);
                g.setFont (juce::FontOptions (TextSize::small));
                static const juce::String word (words::lines::conflictWord); // made once, not at each paint
                const auto wordWidth = juce::roundToInt (juce::TextLayout::getStringWidth (g.getCurrentFont(), word)) + Space::s;
                g.drawText (word, area.removeFromRight (wordWidth), juce::Justification::centredRight, false);
            }

            drawLine (g, area, colour, p.textMuted, line.change.name, line.change.what, line.change.kind == VersionChange::Kind::removed);
            return;
        }

        if (view.shown.lines == Lines::clashes)
        {
            // A conflict, its letter C.
            const auto& clash = view.shown.clashes[(size_t) row];
            takeIconColumn (area, History::rowIconSize);
            static const juce::String letter (words::letters::conflict); // made once, not at each paint
            drawLetter (g, area, letter, p.warning);
            drawLine (g, area, p.text, p.textMuted, words::lines::clashLine (clash.line, clash.what), describeValue (clash, clash.chosen));
            return;
        }

        // Its icon, its name and what changed, its Discard Changes under the pointer, and its letter, in its status's color.
        const auto& change = view.shown.changes[(size_t) row];
        const auto colour = getChangeColour (getKind (change), theme);
        auto& icon = change.isSong ? view.songIcon : change.isMaster ? view.masterIcon : view.trackIcon;
        icon.draw (g, takeIconColumn (area, History::rowIconSize), p.textMuted);
        drawLetter (g, area, getLetter (change), colour);

        if (view.showsActions (row))
            view.discardIcon.draw (
                g, area.removeFromRight (History::actionWidth).toFloat().withSizeKeepingCentre (History::rowIconSize, History::rowIconSize),
                p.text);

        drawLine (g, area, colour, p.textMuted, change.name, change.what, change.kind == VersionChange::Kind::removed);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()) || view.shown.lines == Lines::merge)
            return;

        if (view.shown.lines == Lines::clashes)
        {
            view.showClashMenu (row);
            return;
        }

        // A click selects what changed: its track, or the master; on its arrow, discards it; the right button shows what can
        // be done with it.
        const auto change = view.shown.changes[(size_t) row];
        const auto at = e.getEventRelativeTo (&view.changesList).getPosition();
        selectChange (view.context, change);

        // The command for the line selected, which gets the plug-ins' states first (known bug 166).
        if (! e.mods.isPopupMenu() && view.getPutBackPosition (row).contains (at))
        {
            view.commands.invoke ("version.putBack");
            return;
        }

        if (change.track.isValid() && change.kind != VersionChange::Kind::removed)
            view.context.getSongSelection().selectOnly (change.track);

        if (e.mods.isPopupMenu())
            view.showMenu ({ "version.putBack" });
    }

    void selectedRowsChanged (int row) override
    {
        if (juce::isPositiveAndBelow (row, getNumRows()) && view.shown.lines == Lines::changes)
        {
            const auto change = view.shown.changes[(size_t) row]; // a copy, taken before the model is told
            selectChange (view.context, change);
        }

        view.changesList.repaint(); // the actions on the row selected now
    }

    void returnKeyPressed (int row) override
    {
        if (view.shown.lines == Lines::clashes)
            view.showClashMenu (row);
    }

    juce::String getNameForRow (int row) override { return view.describeChange (row); }

    juce::String getTooltipForRow (int row) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()))
            return {};

        if (view.shown.lines == Lines::merge)
            return words::changeTooltips::merge (view.describeChange (row));

        if (view.shown.lines == Lines::clashes)
            return words::changeTooltips::clash (view.describeChange (row));

        return words::changeTooltips::plain (view.describeChange (row));
    }

private:
    VersionsView& view;
};

//==============================================================================
// The graph: the changes since the last version, the song as it is, then every branch's versions, newest first, each a dot on its
// branch's line, in its branch's column, and on a branch's last version the branch's name; under a version opened, what it
// changed, a row a line. Between the versions, by when each was taken, the automatic saves in grey: a ring in its branch's
// column, or a group's row for those between two versions, with a row for each under it while it is unfolded.
class VersionsView::HistoryModel : public juce::ListBoxModel
{
public:
    explicit HistoryModel (VersionsView& v)
        : view (v)
    {
    }

    int getNumRows() override { return view.getNumHistoryRows(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        const auto& p = getPalette (view);
        auto area = juce::Rectangle<int> (width, height);

        drawListRow (g, view, area.toFloat(), selected, view.historyHover != nullptr && row == view.historyHover->row);

        // From where a first level's chevron is, to inside the row's inset (VS Code's graph, SideBar).
        area = area.withTrimmedLeft (SideBar::rowChevron).withTrimmedRight (Space::s);
        const auto lanes = juce::jmax (1, (int) view.shown.branches.size());
        const auto laneArea = area.removeFromLeft (lanes * History::laneWidth + Space::xs);
        const auto laneCentre = [&laneArea] (int lane)
        { return (float) laneArea.getX() + ((float) lane + 0.5f) * (float) History::laneWidth; };
        const auto middle = (float) height / 2.0f;

        // The lines through this row, under its dot.
        for (const auto& line : view.shown.historyLines)
        {
            if (row < line.top || row > line.bottom || line.top == line.bottom)
                continue;

            const auto top = laneCentre (line.topLane), bottom = laneCentre (line.bottomLane);
            const auto down = line.turnsAtBottom ? top : bottom; // the column it goes down
            g.setColour (view.getBranchColour (line.branch));

            if (row == line.top)
                g.drawLine (top, middle, down, (float) height, History::lineWidth);
            else if (row == line.bottom)
                g.drawLine (down, 0.0f, bottom, middle, History::lineWidth);
            else
                g.drawLine (down, 0.0f, down, (float) height, History::lineWidth);
        }

        const auto dotAt = [&] (const juce::String& branch)
        {
            return juce::Rectangle<float> (History::dotSize, History::dotSize)
                .withCentre ({ laneCentre (view.shown.getLane (branch)), middle });
        };

        // The automatic saves, in grey: when each was taken at its row's end, where the versions' times are (before the play
        // marks' column, while any version has a bounce).
        const auto drawWhen = [&g, &p, &area, this] (juce::int64 time)
        {
            if (view.shown.anyBounce)
                area.removeFromRight (History::playWidth);

            g.setColour (p.textMuted);
            g.setFont (juce::FontOptions (TextSize::small));
            const auto when = describeWhen (juce::Time (time), juce::Time::getCurrentTime());
            g.drawText (when,
                        area.removeFromRight (juce::roundToInt (juce::TextLayout::getStringWidth (g.getCurrentFont(), when)) + Space::xs),
                        juce::Justification::centredRight, false);
        };

        // Those between two versions, folded into one row: its chevron, how many they are, and when the newest was taken.
        if (const auto* group = view.shown.getRowGroup (row))
        {
            (view.state.unfoldedGroups.count (group->since) > 0 ? view.openIcon : view.foldedIcon)
                .draw (
                    g,
                    area.removeFromLeft (SideBar::chevronSize).toFloat().withSizeKeepingCentre (History::rowIconSize, History::rowIconSize),
                    p.textMuted);
            drawWhen (view.shown.snapshots[(size_t) group->first].time);
            g.setColour (p.textMuted);
            g.setFont (juce::FontOptions (TextSize::body));
            g.drawText (describeAutomaticSaves (group->count), area, juce::Justification::centredLeft, true);
            return;
        }

        // One of them: a ring on its branch's line, its clock, why it was taken (and its branch, where that isn't the song's),
        // and its Restore under the pointer; one level in under its group's row.
        if (const auto* snapshot = view.shown.getRowSnapshot (row))
        {
            if (view.shown.getBranchName (snapshot->branchID).isNotEmpty())
            {
                g.setColour (view.getBranchColour (snapshot->branchID));
                g.drawEllipse (dotAt (snapshot->branchID).reduced (History::lineWidth), History::lineWidth / 2.0f);
            }

            if (view.shown.historyRows[(size_t) row].group >= 0)
                area.removeFromLeft (SideBar::chevronSize + SideBar::indent);

            view.clockIcon.draw (g, takeIconColumn (area, History::rowIconSize), p.textMuted);
            drawWhen (snapshot->time);

            if (view.historyHover != nullptr && (row == view.historyHover->row || selected))
                view.discardIcon.draw (g,
                                       area.removeFromRight (History::actionWidth)
                                           .toFloat()
                                           .withSizeKeepingCentre (History::rowIconSize, History::rowIconSize),
                                       p.text);

            drawLine (g, area, p.textMuted, p.textMuted, snapshot->reason,
                      snapshot->branchID != view.shown.getBranchID() && snapshot->branch.isNotEmpty()
                          ? juce::String (words::history::onBranch (snapshot->branch))
                          : juce::String());
            return;
        }

        // A line under its version, one level in from the version's name: its icon, its name and what changed, its Restore under
        // the pointer, and its letter.
        if (const auto* change = view.shown.getRowChange (row))
        {
            const auto theme = getThemeOf (view);
            const auto colour = getChangeColour (getKind (*change), theme);
            area.removeFromLeft (SideBar::chevronSize + SideBar::indent);
            auto& icon = change->isSong ? view.songIcon : change->isMaster ? view.masterIcon : view.trackIcon;
            icon.draw (g, takeIconColumn (area, History::rowIconSize), p.textMuted);
            drawLetter (g, area, getLetter (*change), colour);

            if (view.historyHover != nullptr && (row == view.historyHover->row || selected))
                view.discardIcon.draw (g,
                                       area.removeFromRight (History::actionWidth)
                                           .toFloat()
                                           .withSizeKeepingCentre (History::rowIconSize, History::rowIconSize),
                                       p.text);

            drawLine (g, area, colour, p.textMuted, change->name, change->what, change->kind == VersionChange::Kind::removed);
            return;
        }

        // Its play mark, while any version has a bounce: what is heard in the accent's color.
        if (view.shown.anyBounce)
        {
            const auto mark =
                area.removeFromRight (History::playWidth).toFloat().withSizeKeepingCentre (History::playSize, History::playSize);

            if (view.hasPlayMark (row))
            {
                const auto* version = view.shown.getRowVersion (row);
                const auto heard = version == nullptr ? view.shown.heardVersion.isEmpty() : version->id == view.shown.heardVersion;
                juce::Path triangle;
                triangle.addTriangle (mark.getTopLeft(), mark.getBottomLeft(), { mark.getRight(), mark.getCentreY() });
                g.setColour (heard ? p.accent : p.textMuted);
                g.fillPath (triangle);
            }
        }

        if (row == 0)
        {
            g.setColour (p.textMuted);
            g.fillEllipse (dotAt (view.shown.getBranchID()).reduced (1.0f));
            g.setColour (p.text);
            g.drawEllipse (dotAt (view.shown.getBranchID()).reduced (0.5f), History::lineWidth / 2.0f);
            g.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
            g.drawText (words::history::changesSince, area, juce::Justification::centredLeft, true);
            return;
        }

        const auto* found = view.shown.getRowVersion (row);

        if (found == nullptr)
            return;

        const auto& version = *found;
        g.setColour (view.getBranchColour (version.branch));
        g.fillEllipse (dotAt (version.branch));

        // Its chevron, as a tree's row has one: open while what it changed shows under it.
        (version.id == view.shown.unfoldedVersion ? view.openIcon : view.foldedIcon)
            .draw (g,
                   area.removeFromLeft (SideBar::chevronSize).toFloat().withSizeKeepingCentre (History::rowIconSize, History::rowIconSize),
                   p.textMuted);

        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        const auto when = version.id == view.shown.bouncingVersion
                              ? juce::String (words::history::bouncing (units::percent (view.shown.bouncePercent)))
                              : describeWhen (version.saved, juce::Time::getCurrentTime());
        g.drawText (when, area.removeFromRight (juce::roundToInt (juce::TextLayout::getStringWidth (g.getCurrentFont(), when)) + Space::xs),
                    juce::Justification::centredRight, false);

        // The version open in the song's place, in plain words, in the accent's colour.
        if (version.id == view.shown.openBar.version)
            area.removeFromRight (drawBadge (g, area, words::history::openBadge, p.accent, p.background) + Space::xs);

        // The names of the branches whose last version it is: the current one's filled.
        for (const auto& branch : view.shown.branches)
        {
            if (branch.head != version.id)
                continue;

            const auto isCurrent = branch.id == view.shown.getBranchID();
            const auto hue = getTrackHue (branch.colour, view);
            area.removeFromRight (drawBadge (g, area, branch.name, isCurrent ? hue : hue.withAlpha (History::branchBadgeAlpha),
                                             isCurrent ? p.background : hue)
                                  + Space::xs);
        }

        auto text = area;

        if (version.note.isNotEmpty())
        {
            g.setColour (p.textMuted);
            g.setFont (juce::FontOptions (TextSize::small));
            g.drawText (version.note, text.removeFromBottom (height / 2 - 1), juce::Justification::centredLeft, true);
            text = text.withTrimmedTop (2);
        }

        g.setColour (version.hasOwnName ? p.text : p.textMuted);
        g.setFont (juce::FontOptions (TextSize::body));
        g.drawText (version.name, text, juce::Justification::centredLeft, true);
    }

    juce::String getNameForRow (int row) override { return view.describeHistoryRow (row); }

    juce::String getTooltipForRow (int row) override
    {
        namespace tips = words::historyTooltips;
        const auto heard = view.hasPlayMark (row); // its play mark hears it, which the tooltip says after it

        if (row == 0)
            return heard ? juce::String (tips::withPlayMark (tips::changes)) : juce::String (tips::changes);

        if (const auto* version = view.shown.getLineVersion (row))
            return tips::line (view.describeHistoryRow (row), version->name);

        if (view.shown.getRowGroup (row) != nullptr)
            return tips::group (view.describeHistoryRow (row));

        if (view.shown.getRowSnapshot (row) != nullptr)
            return tips::snapshot (view.describeHistoryRow (row));

        const juce::String tooltip = tips::versionRow (view.describeHistoryRow (row));
        return heard ? juce::String (tips::withPlayMark (tooltip)) : tooltip;
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        selectedRowsChanged (row);
        const auto at = e.getEventRelativeTo (&view.historyList).getPosition();

        if (e.mods.isPopupMenu())
        {
            if (auto menu = view.makeHistoryMenu (row); menu.getNumItems() > 0)
                menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());

            return;
        }

        // A group of automatic saves unfolds, or folds; one of them: its arrow restores the song to it, as one undo step.
        if (view.shown.getRowGroup (row) != nullptr)
        {
            view.unfoldAutomaticSaves (row);
            return;
        }

        if (view.shown.getRowSnapshot (row) != nullptr)
        {
            if (view.getSnapshotRestorePosition (row).contains (at))
                view.commands.invoke ("version.restoreSnapshot");

            return;
        }

        // On its play mark: it is heard (the changes' row: the song again). (Copies of what the description holds, here and
        // below: a call that tells the view of a change replaces the description.)
        if (view.hasPlayMark (row) && view.getPlayMarkPosition (row).contains (at))
        {
            const auto* version = view.shown.getRowVersion (row);
            const auto id = version != nullptr ? version->id : juce::String();
            hearVersion (view.context, id);
            return;
        }

        // A line under a version: its arrow restores it from that version, as one undo step; a click selects its track.
        if (const auto* line = view.shown.getRowChange (row))
        {
            const auto change = *line;

            if (view.getRestorePosition (row).contains (at))
            {
                view.commands.invoke ("version.restoreChange");
                return;
            }

            if (change.track.isValid() && change.kind != VersionChange::Kind::removed)
                view.context.getSongSelection().selectOnly (change.track);

            return;
        }

        // A version unfolds, or folds.
        if (const auto* version = view.shown.getRowVersion (row))
        {
            const auto id = version->id;
            view.unfoldVersion (id);
        }
    }

    // A double-click on a version opens it in the song's place, live (Open Version): what a producer asks of an old version.
    // On the changes' row, Now again.
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        if (view.shown.getRowVersion (row) != nullptr)
            view.commands.invoke ("version.open");
        else if (row == 0)
            view.commands.invoke ("version.backToNow");
    }

    void returnKeyPressed (int row) override
    {
        if (const auto* version = view.shown.getRowVersion (row))
        {
            const auto id = version->id; // a copy: the refresh replaces the description
            view.unfoldVersion (id);
        }
        else if (view.shown.getRowGroup (row) != nullptr)
        {
            view.unfoldAutomaticSaves (row);
        }
    }

    void selectedRowsChanged (int row) override
    {
        // The changes' row, a version, or a line under one, which the commands act on; or an automatic save, which
        // version.restoreSnapshot restores (selected after the version, which selects none); or a group of them, which the view
        // keeps selected as its rows move. Copies of what the description holds, taken before the model is told.
        const auto* line = view.shown.getRowChange (row);
        const auto* lineVersion = view.shown.getLineVersion (row);
        const auto* version = view.shown.getRowVersion (row);
        const auto* snapshot = view.shown.getRowSnapshot (row);
        const auto* group = view.shown.getRowGroup (row);
        const auto change = line != nullptr ? std::optional (*line) : std::nullopt;
        const auto versionID = lineVersion != nullptr ? lineVersion->id : version != nullptr ? version->id : juce::String();
        const auto snapshotTime = snapshot != nullptr ? snapshot->time : 0;
        view.selectedGroup = group != nullptr ? std::optional (group->since) : std::nullopt;

        if (change.has_value())
            selectVersionChange (view.context, versionID, change);
        else
            selectVersion (view.context, versionID);

        selectSnapshot (view.context, snapshotTime);

        view.historyList.repaint(); // the actions on the row selected now
    }

private:
    VersionsView& view;
};

//==============================================================================
// Undo History: the song's undo steps newest first, those undone dimmed with Redo's arrow above the one the song is at, which
// says "now" at its end, and under the oldest, the song before them. A click on a row goes back or forth to it; the keys move
// the selection, and Return goes to the row selected. The row selected is the one the song is at, until the keys move it.
class VersionsView::UndoHistoryModel : public juce::ListBoxModel
{
public:
    explicit UndoHistoryModel (VersionsView& v)
        : view (v)
    {
    }

    int getNumRows() override { return view.getNumUndoRows(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()))
            return;

        const auto& p = getPalette (view);
        const auto now = view.getUndoNowRow();
        drawListRow (g, view, juce::Rectangle<int> (width, height).toFloat(), selected,
                     view.undoHover != nullptr && row == view.undoHover->row);
        auto area = getRowContent (width, height);

        if (row == now)
        {
            g.setColour (p.textMuted);
            g.setFont (juce::FontOptions (TextSize::small));
            static const juce::String nowText (words::undo::nowMark); // made once, not at each paint
            g.drawText (
                nowText,
                area.removeFromRight (juce::roundToInt (juce::TextLayout::getStringWidth (g.getCurrentFont(), nowText)) + Space::xs),
                juce::Justification::centredRight, false);
        }

        const auto icon = takeIconColumn (area, History::rowIconSize);

        if (row < now)
            view.redoIcon.draw (g, icon, p.textMuted);

        g.setColour (row < now || row == getNumRows() - 1 ? p.textMuted : p.text);
        g.setFont (juce::FontOptions (TextSize::body));
        g.drawText (getStepName (row), area, juce::Justification::centredLeft, true);
    }

    juce::String getNameForRow (int row) override { return view.describeUndoRow (row); }

    juce::String getTooltipForRow (int row) override
    {
        const auto now = view.getUndoNowRow();
        return row == now                ? juce::String (words::undo::here)
               : row < now               ? juce::String (words::undo::redoTo)
               : row == getNumRows() - 1 ? juce::String (words::undo::undoAll)
                                         : juce::String (words::undo::undoAfter);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            view.goToUndoRow (row);
    }

    void returnKeyPressed (int row) override { view.goToUndoRow (row); }

    // A step's name, or what the song was before them all (the last row).
    juce::String getStepName (int row) const
    {
        const auto& steps = view.undoHistory.steps;

        if (row >= (int) steps.size())
            return words::undo::beforeSteps;

        const auto& name = steps[steps.size() - 1 - (size_t) row];
        return name.isNotEmpty() ? name : juce::String (words::undo::aChange);
    }

private:
    VersionsView& view;
};

//==============================================================================
VersionsView::VersionsView (CommandBridge& bridge, ProjectContext& projectContext, Settings& s)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      commands (bridge),
      context (projectContext),
      settings (s),
      title (words::title),
      branchButton (std::make_unique<BranchButton>()),
      moreButton (words::buttons::more, Icon::moreActions),
      messageField (std::make_unique<MessageField>()),
      saveButton (words::buttons::save, Icon::check),
      saveMenuButton (words::buttons::saveChoices, Icon::expanded),
      changesSection (std::make_unique<SectionHeader> (words::sections::changes, SectionHeader::Style::group)),
      historySection (std::make_unique<SectionHeader> (words::sections::history, SectionHeader::Style::pane)),
      undoSection (std::make_unique<SectionHeader> (words::sections::undoHistory, SectionHeader::Style::pane)),
      changesModel (std::make_unique<ChangesModel> (*this)),
      historyModel (std::make_unique<HistoryModel> (*this)),
      undoModel (std::make_unique<UndoHistoryModel> (*this)),
      changesList (words::sections::changes, changesModel.get()),
      historyList (words::sections::history, historyModel.get()),
      undoList (words::sections::undoHistory, undoModel.get())
{
    setTitle (words::title);

    // Its icon gives it the keys (and a screen reader its name), not the version's name field, so that Space plays on; Tab
    // goes on into its parts.
    setWantsKeyboardFocus (true);

    for (auto* label : { &emptyText, &roomText, &newerText })
    {
        label->setFont (juce::FontOptions (TextSize::small));
        label->setJustificationType (juce::Justification::topLeft);
        setThemeColour (*label, juce::Label::textColourId, &Palette::textMuted);
    }

    roomText.setTitle (words::titles::room);
    branchButton->onClick = [this] { commands.invoke ("version.pickBranch"); };
    setButtonIntent (moreButton, ButtonIntent::open);
    moreButton.setQuiet (true);
    moreButton.onClick = [this] { makeMoreMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&moreButton)); };
    title.addAction (moreButton);

    // One field, as VS Code's message: its first line names the version, the lines after it are its note.
    messageField->setTitle (words::titles::message);
    messageField->setMultiLine (true, true);
    messageField->setReturnKeyStartsNewLine (true);
    messageField->setScrollbarsShown (true);
    messageField->setFont (juce::FontOptions (TextSize::body));
    messageField->addListener (this);
    messageField->onSave = [this]
    {
        takeMessage(); // as typed, the last key too
        commands.invoke ("version.save");
    };

    // Save Version across the view in the accent color, its menu's part joined at its right end.
    setButtonIntent (saveButton, ButtonIntent::act);
    saveButton.setAccented (true);
    saveButton.setConnectedEdges (juce::Button::ConnectedOnRight);
    saveButton.onClick = [this]
    {
        takeMessage();
        commands.invoke ("version.save");
    };

    setButtonIntent (saveMenuButton, ButtonIntent::open);
    saveMenuButton.setAccented (true);
    saveMenuButton.setConnectedEdges (juce::Button::ConnectedOnLeft);
    saveMenuButton.onClick = [this] { makeSaveMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&saveMenuButton)); };

    // The group's action under the pointer, as VS Code's.
    changesSection->addAction (Icon::undo, words::discardAll, [this] { commands.invoke ("version.discardAll"); });

    for (auto* section : { changesSection.get(), historySection.get(), undoSection.get() })
        section->onClick = [this] { resized(); };

    undoSection->setToggleState (false, juce::dontSendNotification); // folded at first, its count on its badge
    undoSection->onClick = [this]
    {
        resized();

        if (const auto now = getUndoNowRow(); now >= 0)
            undoList.scrollToEnsureRowIsOnscreen (now); // opened, the row the song is at in view
    };

    setButtonIntent (doneButton, ButtonIntent::act);
    doneButton.setButtonText (::phazite::text::ui::components::buttons::done);
    doneButton.onClick = [this] { commands.invoke ("version.showChanges"); };
    setButtonIntent (mergeButton, ButtonIntent::act);
    mergeButton.setButtonText (words::buttons::merge);
    mergeButton.onClick = [this] { commands.invoke ("version.finishMerge"); };
    setButtonIntent (cancelButton, ButtonIntent::act);
    cancelButton.setButtonText (::phazite::text::ui::components::buttons::cancel);
    cancelButton.onClick = [this] { commands.invoke ("version.cancelMerge"); };
    newerText.setTitle (words::titles::newer);
    setButtonIntent (newerButton, ButtonIntent::act);
    newerButton.onClick = [this] { commands.invoke ("version.takeNewer"); };

    // The bar of the version open in the song's place: what it is, and the ways on from it.
    openText.setTitle (words::titles::open);
    openText.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
    openText.setJustificationType (juce::Justification::topLeft);
    setThemeColour (openText, juce::Label::textColourId, &Palette::focus); // reads as text (4.5:1), as the transport bar's
    setButtonIntent (backButton, ButtonIntent::act);
    backButton.setButtonText (words::buttons::backToNow);
    backButton.onClick = [this] { commands.invoke ("version.backToNow"); };
    setButtonIntent (branchHereButton, ButtonIntent::act);
    branchHereButton.setButtonText (words::buttons::branchHere);
    branchHereButton.onClick = [this]
    {
        selectVersion (context, getVersionOpen());
        commands.invoke ("version.newBranch");
    };
    setButtonIntent (openBounceButton, ButtonIntent::act);
    openBounceButton.setButtonText (words::buttons::hearBounce);
    openBounceButton.onClick = [this]
    {
        selectVersion (context, getVersionOpen());
        commands.invoke ("version.hear");
    };

    for (auto* list : { &changesList, &historyList, &undoList })
    {
        list->setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list->setTitle (list->getName());
    }

    changesList.setRowHeight (History::changeRowHeight);
    historyList.setRowHeight (History::versionRowHeight);
    undoList.setRowHeight (History::changeRowHeight);

    const auto repaintRows = [] (juce::ListBox& list)
    {
        return [&list] (int previous, int row)
        {
            list.repaintRow (previous);
            list.repaintRow (row);
        };
    };

    changesHover = std::make_unique<ListRowHover> (changesList, repaintRows (changesList));
    historyHover = std::make_unique<ListRowHover> (historyList, repaintRows (historyList));
    undoHover = std::make_unique<ListRowHover> (undoList, repaintRows (undoList));

    for (auto* c :
         std::initializer_list<juce::Component*> { &title, branchButton.get(), messageField.get(), &saveButton, &saveMenuButton,
                                                   changesSection.get(), &changesList, historySection.get(), &historyList, &undoList })
        addAndMakeVisible (c);

    for (auto* c : std::initializer_list<juce::Component*> { &emptyText, &doneButton, &mergeButton, &cancelButton, &roomText, &newerText,
                                                             &newerButton, undoSection.get(), &openText, &backButton, &branchHereButton,
                                                             &openBounceButton })
        addChildComponent (c);

    refreshTooltips();
    context.addListener (this);
    followBounceSetting();
    refreshInSight();
}

VersionsView::~VersionsView()
{
    changesHover = nullptr;
    historyHover = nullptr;
    undoHover = nullptr;
    context.removeListener (this);
}

juce::Button& VersionsView::getUndoHistorySection() noexcept
{
    return *undoSection;
}

int VersionsView::getNumUndoRows() const noexcept
{
    return undoHistory.steps.empty() ? 0 : (int) undoHistory.steps.size() + 1; // the steps, and the song before them
}

int VersionsView::getUndoNowRow() const noexcept
{
    return undoHistory.steps.empty() ? -1 : (int) undoHistory.steps.size() - undoHistory.done;
}

juce::String VersionsView::describeUndoRow (int row) const
{
    if (! juce::isPositiveAndBelow (row, getNumUndoRows()))
        return {};

    const auto now = getUndoNowRow();
    const auto name = undoModel->getStepName (row);
    return row == now ? juce::String (words::undo::now (name)) : row < now ? juce::String (words::undo::undone (name)) : name;
}

void VersionsView::goToUndoRow (int row)
{
    // A row is the song as it was after its step, the last row as it was before them all: so many steps done.
    if (juce::isPositiveAndBelow (row, getNumUndoRows()))
        goToUndoStep (context, (int) undoHistory.steps.size() - row);
}

void VersionsView::refreshUndoHistory()
{
    showUndoHistory (getUndoHistory (context), context.hasProject());
}

void VersionsView::showUndoHistory (UndoHistoryInfo history, bool hasProject)
{
    // What the description holds of it too, so that the next one isn't told from this one by it alone.
    shown.undoHistory = history;
    shown.hasProject = hasProject;

    if (history == undoHistory && undoSection->isVisible() == hasProject)
        return;

    undoHistory = std::move (history);
    undoSection->set (words::sections::undoHistory, {}, (int) undoHistory.steps.size());
    undoSection->setVisible (hasProject);
    undoList.updateContent();
    resized();

    // The row the song is at, selected and in view.
    if (const auto now = getUndoNowRow(); now >= 0)
        undoList.selectRow (now);
    else
        undoList.deselectAllRows();

    undoList.repaint();
}

juce::String VersionsView::describeSnapshot (int index) const
{
    if (! juce::isPositiveAndBelow (index, (int) shown.snapshots.size()))
        return {};

    // "Automatic save, 5 min, on main"; with why it was taken where that says more: "Automatic save, Before Restore, now".
    const auto& snapshot = shown.snapshots[(size_t) index];
    namespace said = words::snapshots;
    const auto when = describeWhen (juce::Time (snapshot.time), juce::Time::getCurrentTime());
    const auto saysWhy = ! snapshot.automatic; // one taken for another reason says it

    if (snapshot.branch.isEmpty())
        return saysWhy ? said::withReason (snapshot.reason, when) : said::plain (when);

    return saysWhy ? said::withReasonOnBranch (snapshot.reason, when, snapshot.branch) : said::onBranch (when, snapshot.branch);
}

int VersionsView::getSnapshotRow (int index) const
{
    return shown.getSnapshotRow (index);
}

int VersionsView::getSnapshotGroupRow (int index) const
{
    return shown.getSnapshotGroupRow (index);
}

void VersionsView::unfoldAutomaticSaves (int row)
{
    const auto* group = shown.getRowGroup (row);

    if (group == nullptr)
        return;

    // Another click folds it. Its row stays where it is, and selected.
    const auto since = group->since;

    if (state.unfoldedGroups.erase (since) == 0)
        state.unfoldedGroups.insert (since);

    selectSnapshot (context, 0); // one of its rows, selected, goes out of sight as it folds
    selectedGroup = since;
    refresh();
    historyList.selectRow (row, true, true);
    historyList.repaint();
}

juce::Rectangle<int> VersionsView::getSnapshotRestorePosition (int row) const
{
    // Before the time at its end (HistoryModel::paintListBoxItem()), under the pointer or on the row selected.
    const auto* snapshot = shown.getRowSnapshot (row);

    if (snapshot == nullptr || historyHover == nullptr || (row != historyHover->row && ! historyList.isRowSelected (row)))
        return {};

    const auto when = describeWhen (juce::Time (snapshot->time), juce::Time::getCurrentTime());
    const auto whenWidth =
        juce::roundToInt (juce::TextLayout::getStringWidth (juce::Font (juce::FontOptions (TextSize::small)), when)) + Space::xs;
    return historyList.getRowPosition (row, true)
        .withTrimmedRight (Space::s + (shown.anyBounce ? History::playWidth : 0) + whenWidth)
        .removeFromRight (History::actionWidth);
}

juce::TextEditor& VersionsView::getMessageField() noexcept
{
    return *messageField;
}

juce::Button& VersionsView::getBranchButton() noexcept
{
    return *branchButton;
}

juce::Button& VersionsView::getChangesSection() noexcept
{
    return *changesSection;
}

juce::Button& VersionsView::getHistorySection() noexcept
{
    return *historySection;
}

juce::String VersionsView::getChangesHeading() const
{
    return changesSection->getText();
}

void VersionsView::refreshTooltips()
{
    namespace tips = words::tooltips;
    saveButton.setTooltip (withShortcut (commands, tips::save, "version.save"));
    saveMenuButton.setTooltip (tips::saveChoices);
    messageField->setTooltip (tips::message);
    changesList.setTooltip (tips::changes);
    doneButton.setTooltip (withShortcut (commands, tips::done, "version.showChanges"));
    newerButton.setTooltip (withShortcut (commands, tips::newer, "version.takeNewer"));
    mergeButton.setTooltip (withShortcut (commands, tips::merge, "version.finishMerge"));
    cancelButton.setTooltip (withShortcut (commands, tips::cancel, "version.cancelMerge"));
    branchButton->setTooltip (withShortcut (commands, tips::branch, "version.pickBranch"));
    moreButton.setTooltip (tips::more);
    historySection->setTooltip (tips::historySection);
    historyList.setTooltip (tips::history);
    undoSection->setTooltip (tips::undoSection);
    undoList.setTooltip (tips::undo);
    roomText.setTooltip (tips::room);
}

juce::PopupMenu VersionsView::makeSaveMenu()
{
    juce::PopupMenu menu;
    addCommandItems (menu, commands, { "version.save" });
    menu.addSeparator();
    addCommandItems (menu, commands, { "version.bounceEach" });
    return menu;
}

juce::PopupMenu VersionsView::makeMoreMenu()
{
    // As VS Code's Source Control menu: the commands by what they act on.
    juce::PopupMenu menu, versionMenu, changesMenu, branchMenu;
    addCommandItems (versionMenu, commands, { "version.save", "version.undoLast" });
    versionMenu.addSeparator();
    addCommandItems (versionMenu, commands, { "version.bounceEach" });
    addCommandItems (changesMenu, commands, { "version.discardAll" });
    addCommandItems (branchMenu, commands,
                     { "version.takeNewer", "version.pickBranch", "version.mergeBranch", "version.renameBranch", "version.deleteBranch" });
    menu.addSubMenu (words::menus::version, versionMenu);
    menu.addSubMenu (words::menus::changes, changesMenu);
    menu.addSubMenu (words::menus::branch, branchMenu);
    menu.addSeparator();
    addCommandItems (menu, commands, { "version.showAutomatic" });
    menu.addSeparator();
    addCommandItems (menu, commands, { "version.exportDawProject", "project.importDawProject" });
    menu.addSeparator();
    addCommandItems (menu, commands, { "project.cleanUpAudio", "version.verify", "version.recover", "version.resetToReadable" });
    return menu;
}

bool VersionsView::hasPlayMark (int row) const
{
    if (! shown.anyBounce)
        return false;

    const auto* version = shown.getRowVersion (row);
    return row == 0 || (version != nullptr && version->hasBounce);
}

int VersionsView::getHistoryRow (const juce::String& versionID) const
{
    return shown.getHistoryRow (versionID);
}

void VersionsView::selectHistoryRow()
{
    // A version selected from elsewhere (the bar of the version open, a picker) takes the selection from a group of automatic
    // saves, as the model takes it from an automatic save (selectVersion()).
    if (shown.selectedVersion.isNotEmpty())
        selectedGroup.reset();

    // An automatic save selected, wherever its row went. Folded into a group since (another was taken beside it), its
    // group's row is selected in its place; gone (thinned away, or Show Automatic Saves switched off), nothing of it stays
    // selected, so that its command is never there for a row nobody sees.
    if (const auto time = shown.selectedSnapshot; time != 0)
    {
        const auto& snapshots = shown.snapshots;
        const auto found = std::find_if (snapshots.begin(), snapshots.end(), [time] (const SnapshotInfo& s) { return s.time == time; });
        const auto index = found != snapshots.end() ? (int) (found - snapshots.begin()) : -1;

        if (const auto row = shown.getSnapshotRow (index); row >= 0)
        {
            if (historyList.getSelectedRow() != row && historyList.getNumSelectedRows() > 0)
                historyList.selectRow (row, true, true);

            return;
        }

        selectSnapshot (context, 0);
        shown.selectedSnapshot = 0; // as the model has it now

        if (const auto* group = shown.getRowGroup (shown.getSnapshotGroupRow (index)))
            selectedGroup = group->since;
    }

    // A group of them selected, wherever its row went.
    if (selectedGroup.has_value())
    {
        for (int row = 0; row < (int) shown.historyRows.size(); ++row)
        {
            if (const auto* group = shown.getRowGroup (row); group != nullptr && group->since == *selectedGroup)
            {
                if (historyList.getSelectedRow() != row && historyList.getNumSelectedRows() > 0)
                    historyList.selectRow (row, true, true);

                return;
            }
        }

        selectedGroup.reset(); // its group went (a version saved since it was taken, its saves thinned to one, or all hidden)
    }

    // What the model selects, wherever its row went: a line under a version, the version, or the changes' row.
    const auto& line = shown.selectedVersionChange;
    auto row = shown.getHistoryRow (shown.selectedVersion);

    if (line.has_value() && row >= 0)
    {
        for (int r = row + 1; r < (int) shown.historyRows.size() && shown.getRowChange (r) != nullptr; ++r)
        {
            const auto* change = shown.getRowChange (r);

            if (change->track == line->track && change->isSong == line->isSong && change->isMaster == line->isMaster)
                row = r;
        }
    }

    if (row >= 0 && historyList.getSelectedRow() != row && historyList.getNumSelectedRows() > 0)
        historyList.selectRow (row, true, true);
}

void VersionsView::unfoldVersion (const juce::String& versionID)
{
    // Another click folds it; one version unfolds at a time. (A copy of its id: the one given may be the description's, which
    // the refresh replaces.)
    const auto id = versionID;
    state.unfoldedVersion = shown.unfoldedVersion == id ? juce::String() : id;
    refresh();

    if (const auto row = shown.getHistoryRow (id); row >= 0)
        historyList.selectRow (row, true, true);

    historyList.repaint();
}

juce::Rectangle<int> VersionsView::getRestorePosition (int row) const
{
    // Before the letter of a line under its version, inside the row's margin (HistoryModel::paintListBoxItem()).
    if (shown.getRowChange (row) == nullptr || historyHover == nullptr || (row != historyHover->row && ! historyList.isRowSelected (row)))
        return {};

    return historyList.getRowPosition (row, true).withTrimmedRight (Space::s + History::letterWidth).removeFromRight (History::actionWidth);
}

juce::PopupMenu VersionsView::makeHistoryMenu (int row)
{
    // Grouped: opening it, live; going back to it; branching and merging; its name; its bounce, and hearing that; and exporting
    // it. A line under a version: restoring it. The changes' row: back to Now, or to the song from a bounce heard.
    juce::PopupMenu menu;
    const auto group = [this, &menu] (std::initializer_list<const char*> ids)
    {
        if (menu.getNumItems() > 0)
            menu.addSeparator();

        addCommandItems (menu, commands, ids);
    };

    if (shown.getRowChange (row) != nullptr)
    {
        group ({ "version.restoreChange" });
        return menu;
    }

    // An automatic save: restoring the song to it. A group of them: nothing, as a click unfolds it.
    if (shown.getRowSnapshot (row) != nullptr)
    {
        group ({ "version.restoreSnapshot" });
        return menu;
    }

    if (shown.getRowGroup (row) != nullptr)
        return menu;

    if (const auto* version = shown.getRowVersion (row))
    {
        group ({ version->id == shown.openBar.version ? "version.backToNow" : "version.open" });
        group ({ "version.bringBack", "version.takeFrom" });
        group ({ "version.newBranch", "version.merge" });

        if (shown.lastVersion == version->id)
            group ({ "version.editMessage", "version.undoLast" });
        else
            group ({ "version.editMessage" });

        group ({ "version.hear", "version.bounce", "version.deleteBounce" });
        group ({ "version.exportDawProject" });
        return menu;
    }

    group ({ "version.backToNow", "version.hear" });
    group ({ "version.newBranch" });
    group ({ "version.exportDawProject" });
    return menu;
}

juce::Rectangle<int> VersionsView::getPlayMarkPosition (int row) const
{
    // The last column of the row, inside its margin (HistoryModel::paintListBoxItem()).
    const auto bounds = historyList.getRowPosition (row, true);
    return bounds.withTrimmedRight (Space::s).removeFromRight (History::playWidth);
}

bool VersionsView::showsActions (int row) const
{
    return juce::isPositiveAndBelow (row, (int) shown.changes.size()) && shown.lines == Lines::changes
           && (row == changesHover->row || changesList.isRowSelected (row));
}

juce::Rectangle<int> VersionsView::getPutBackPosition (int row) const
{
    // Before the letter, inside the row's margin (ChangesModel::paintListBoxItem()).
    if (! showsActions (row))
        return {};

    return changesList.getRowPosition (row, true).withTrimmedRight (Space::s + History::letterWidth).removeFromRight (History::actionWidth);
}

juce::Colour VersionsView::getBranchColour (const juce::String& id) const
{
    for (const auto& branch : shown.branches)
        if (branch.id == id)
            return getTrackHue (branch.colour, *this);

    return getPalette (*this).textMuted;
}

juce::String VersionsView::describeChange (int row) const
{
    if (! juce::isPositiveAndBelow (row, getNumChanges()))
        return {};

    if (shown.lines == Lines::merge)
    {
        const auto& line = shown.mergeLines[(size_t) row];
        return line.clashes ? juce::String (words::lines::inMerge (describeChangeLine (line.change))) : describeChangeLine (line.change);
    }

    if (shown.lines == Lines::clashes)
    {
        const auto& clash = shown.clashes[(size_t) row];
        return words::lines::conflict (clash.line, clash.what, describeValue (clash, clash.chosen));
    }

    return describeChangeLine (shown.changes[(size_t) row]);
}

juce::String VersionsView::getChangeLetter (int row) const
{
    if (shown.lines == Lines::merge && juce::isPositiveAndBelow (row, (int) shown.mergeLines.size()))
        return getLetter (shown.mergeLines[(size_t) row].change);

    if (shown.lines == Lines::changes && juce::isPositiveAndBelow (row, (int) shown.changes.size()))
        return getLetter (shown.changes[(size_t) row]);

    return shown.lines == Lines::clashes && juce::isPositiveAndBelow (row, (int) shown.clashes.size())
               ? juce::String (words::letters::conflict)
               : juce::String();
}

juce::String VersionsView::describeHistoryRow (int row) const
{
    if (row == 0)
        return shown.heardVersion.isEmpty() && shown.anyBounce ? juce::String (words::history::changesSinceHeard)
                                                               : juce::String (words::history::changesSince);

    // A line under its version: "Bass, Modified: volume".
    if (const auto* change = shown.getRowChange (row))
        return describeChangeLine (*change);

    // The automatic saves: "6 automatic saves, 5 min, open", "Automatic save, 5 min, on main".
    if (const auto* group = shown.getRowGroup (row))
    {
        const auto saves =
            withClause (describeAutomaticSaves (group->count),
                        describeWhen (juce::Time (shown.snapshots[(size_t) group->first].time), juce::Time::getCurrentTime()));
        return state.unfoldedGroups.count (group->since) > 0 ? withClause (saves, words::history::open) : saves;
    }

    if (shown.getRowSnapshot (row) != nullptr)
        return describeSnapshot (shown.historyRows[(size_t) row].snapshot);

    const auto* found = shown.getRowVersion (row);

    if (found == nullptr)
        return {};

    const auto& version = *found;
    auto text = withClause (version.name, describeWhen (version.saved, juce::Time::getCurrentTime()));

    if (const auto branch = shown.getBranchName (version.branch); branch.isNotEmpty())
        text = withClause (text, words::history::onBranch (branch));

    if (version.hasBounce)
        text = withClause (text, version.id == shown.heardVersion ? words::history::heard : words::history::withBounce);
    else if (version.id == shown.bouncingVersion)
        text = withClause (text, words::history::bouncingNow);

    if (version.note.isNotEmpty())
        text = withSentence (text, version.note);

    if (version.madeBy.isNotEmpty())
        text = withSentence (text, words::history::madeBy (version.madeBy));

    // What it changed, where its name doesn't say it; and whether what it changed shows under it.
    if (version.hasOwnName && version.summary.isNotEmpty() && version.summary != version.name)
        text = withSentence (text, version.summary);

    if (version.id == shown.unfoldedVersion)
        text = withClause (text, words::history::open);

    return text;
}

void VersionsView::showMenu (std::initializer_list<const char*> commandIDs)
{
    juce::PopupMenu menu;
    addCommandItems (menu, commands, commandIDs);
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void VersionsView::showClashMenu (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) shown.clashes.size()))
        return;

    // Its three values, the one the song has ticked: a choice is heard at once.
    juce::PopupMenu menu;
    const auto& clash = shown.clashes[(size_t) index];

    for (int value : { 1, 2, 0 })
        menu.addItem (words::clashChoice (getClashChoiceName (value), clash.values[value]), true, clash.chosen == value,
                      [this, index, value] { chooseClash (context, index, value); });

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void VersionsView::refreshInSight()
{
    if (isInSight (*this))
        refresh();
    else
        stale = true;
}

void VersionsView::refreshWhereStale()
{
    if (stale && isInSight (*this))
        refresh();
}

void VersionsView::showAutomaticSavesChanged()
{
    // Switched off, no automatic save stays selected, nor a group of them, whether the view shows or not: Restore This
    // Automatic Save is never there for a row nobody sees (selectHistoryRow() does it as the view reads the model).
    if (! settings.get (Settings::versionShowAutomatic))
    {
        selectSnapshot (context, 0);
        selectedGroup.reset();
    }

    refreshInSight();
}

void VersionsView::followBounceSetting()
{
    if (const auto bounces = settings.get (Settings::versionBounce); getBounceWithVersion (context) != bounces)
        setBounceWithVersion (context, bounces);
}

void VersionsView::refresh()
{
    // The model's description of what shows, for what this keeps of its own; nothing to do while it is the one that shows.
    stale = false;
    state.showsAutomaticSaves = settings.get (Settings::versionShowAutomatic);
    state.saveKey = formatKey (juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::commandModifier, 0).getTextDescription())
                        // not user text: the key's name in JUCE's description, which the table's takes the place of
                        .replace ("Return", juce::String (shared::enterKey));
    auto next = describeVersionsView (context, state);
    state.unfoldedVersion = next.unfoldedVersion; // a version unfolded that went is folded

    if (hasShown && next == shown)
        return;

    const auto wasBar = hasShown ? shown.openBar : VersionsViewDescription::OpenBar();
    shown = std::move (next);
    hasShown = true;
    showOpenBar (wasBar);

    // What needs saying first, else the room the history takes, at the foot; the branch's versions the song didn't grow from,
    // under Save Version, with the button that takes them in.
    roomText.setText (shown.roomText, juce::dontSendNotification);
    roomText.setVisible (shown.roomText.isNotEmpty());
    newerText.setText (shown.newerText, juce::dontSendNotification);
    newerText.setVisible (shown.newerText.isNotEmpty());
    newerButton.setButtonText (shown.takeNewerName);
    newerButton.setVisible (shown.offersTakeNewer);

    showThemeColours();
    branchButton->setVisible (shown.branch.has_value());

    const auto& heading = shown.changesHeading;
    changesSection->set (heading.title, heading.detail, heading.count);
    historySection->set (words::sections::history, {}, 0);
    changesSection->setActionsAllowed (shown.changesActions);
    doneButton.setVisible (shown.showsDone);
    mergeButton.setVisible (shown.showsMerge);
    cancelButton.setVisible (shown.showsCancel);
    emptyText.setText (shown.emptyText, juce::dontSendNotification);
    emptyText.setVisible (shown.emptyText.isNotEmpty());

    // The draft the model holds, when it changed there (empty again once a version was saved with it, or another project's):
    // what is being typed stays as it is.
    if (shown.draft != takenMessage)
    {
        takenMessage = shown.draft;
        messageField->setText (shown.draft, false);
    }

    messageField->setEnabled (shown.keepsVersions);
    saveButton.setEnabled (shown.canSave);
    saveMenuButton.setEnabled (shown.keepsVersions);
    saveButton.setButtonText (shown.saveText);

    changesList.updateContent();
    historyList.updateContent();
    selectHistoryRow();
    changesList.repaint();
    historyList.repaint();
    const auto now = juce::Time::getCurrentTime(); // the times the history is drawn with now
    drawnTimes = describeTimes (now);
    timesMinute = now.toMilliseconds() / 60000;
    showUndoHistory (shown.undoHistory, shown.hasProject);
    resized();
}

void VersionsView::showThemeColours()
{
    // The branch button's name in its branch's colour (the theme's muted text while the song is on none), and the name field's
    // prompt in the theme's muted text.
    const auto& p = getPalette (*this);
    branchButton->setBranch (shown.branch.has_value() ? shown.branch->name : juce::String(),
                             shown.branch.has_value() ? getTrackHue (shown.branch->colour, *this) : p.textMuted);
    messageField->setTextToShowWhenEmpty (shown.fieldPrompt, p.textMuted);
}

void VersionsView::lookAndFeelChanged()
{
    showThemeColours();
}

std::vector<juce::String> VersionsView::describeTimes (juce::Time now) const
{
    // Each row's that shows one: a version's, an automatic save's, a group's (its newest).
    std::vector<juce::String> times;

    for (int row = 0; row < (int) shown.historyRows.size(); ++row)
    {
        if (const auto* version = shown.getRowVersion (row))
            times.push_back (describeWhen (version->saved, now));
        else if (const auto* snapshot = shown.getRowSnapshot (row))
            times.push_back (describeWhen (juce::Time (snapshot->time), now));
        else if (const auto* group = shown.getRowGroup (row))
            times.push_back (describeWhen (juce::Time (shown.snapshots[(size_t) group->first].time), now));
    }

    return times;
}

bool VersionsView::showTimesAt (juce::Time now)
{
    // A look once a minute, as no time the history shows reads otherwise within one.
    const auto minute = now.toMilliseconds() / 60000;

    if (minute == timesMinute)
        return false;

    timesMinute = minute;
    auto times = describeTimes (now);

    if (times == drawnTimes)
        return false;

    drawnTimes = std::move (times);
    historyList.repaint();
    return true;
}

void VersionsView::refreshOpenBar()
{
    const auto was = shown.openBar;
    shown.openBar = describeOpenVersionBar (context, shown.versions);
    showOpenBar (was);
}

void VersionsView::showOpenBar (const VersionsViewDescription::OpenBar& was)
{
    // "Looking at "Verse 2" (3 days ago)", with Back to Now (greyed while the version can't go yet, saying why), Create Branch
    // Here and, where it offers it, Hear Its Bounce; laid out again where what it says changed.
    const auto& bar = shown.openBar;
    openText.setText (bar.text, juce::dontSendNotification);

    for (auto* c : std::initializer_list<juce::Component*> { &openText, &backButton, &branchHereButton })
        c->setVisible (bar.version.isNotEmpty());

    backButton.setEnabled (bar.whyNotBack.isEmpty());
    backButton.setTooltip (bar.whyNotBack);
    openBounceButton.setVisible (bar.offersBounce);

    if (was.version != bar.version || was.text != bar.text)
    {
        historyList.repaint(); // its row's mark
        resized();
    }
}

bool VersionsView::keyPressed (const juce::KeyPress& key)
{
    // Escape, while a version is open: back to Now, as the bar's button.
    if (key == juce::KeyPress::escapeKey && getVersionOpen().isNotEmpty())
        return commands.invoke ("version.backToNow");

    return false;
}

void VersionsView::takeMessage()
{
    const auto text = messageField->getText();
    setVersionDraft (context, text.upToFirstOccurrenceOf ("\n", false, false).trim(),
                     text.fromFirstOccurrenceOf ("\n", false, false).trim());
    takenMessage = getVersionDraft (context);
    shown.draft = takenMessage; // what the field shows now: the next description is told from this one by more than the typing
}

void VersionsView::textEditorTextChanged (juce::TextEditor&)
{
    takeMessage();
    resized(); // the message grows with its lines
}

void VersionsView::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void VersionsView::resized()
{
    // As VS Code's side bar lays out its Source Control (SideBar): the lists as wide as the panel, their rows inset; the fields
    // and buttons in rows of their own, from the panel's sides.
    ++layouts;
    auto area = getLocalBounds();
    const auto inField = [] (juce::Rectangle<int> row, int height)
    {
        const auto field = row.withTrimmedLeft (SideBar::fieldLeft).withTrimmedRight (SideBar::fieldRight);
        return field.withSizeKeepingCentre (field.getWidth(), height);
    };

    // The title and the view's menu; then the version open in the song's place, across the view's top; then the branch, on a
    // row of its own, as the panel is narrow.
    title.setBounds (area.removeFromTop (SideBar::titleHeight));

    if (openText.isVisible())
    {
        const auto textWidth = juce::jmax (1, area.getWidth() - SideBar::fieldLeft - SideBar::fieldRight);
        juce::AttributedString said (openText.getText());
        said.setFont (openText.getFont());
        juce::TextLayout saidLayout;
        saidLayout.createLayout (said, (float) textWidth);
        openText.setBounds (area.removeFromTop (juce::roundToInt (saidLayout.getHeight()) + History::noteHeight)
                                .withTrimmedLeft (SideBar::fieldLeft - openText.getBorderSize().getLeft())
                                .withTrimmedRight (SideBar::fieldRight));

        for (auto* button : { &backButton, &branchHereButton, &openBounceButton })
            if (button->isVisible())
                button->setBounds (inField (area.removeFromTop (SideBar::buttonRowHeight), SideBar::controlHeight));
    }

    if (branchButton->isVisible())
        branchButton->setBounds (area.removeFromTop (ListRow::height).reduced ((int) ListRow::inset, 0));

    // The name field, as tall as its lines as they wrap, up to a few: one line as tall as VS Code's, in its row.
    const auto lineHeight = juce::roundToInt (messageField->getFont().getHeight() * 1.2f);
    const auto fieldWidth = area.getWidth() - SideBar::fieldLeft - SideBar::fieldRight;
    // not user text: a letter measured, never drawn, for an empty field's line height
    juce::AttributedString text (messageField->getText().isEmpty() ? juce::String ("M") : messageField->getText());
    text.setFont (messageField->getFont());
    juce::TextLayout layout;
    layout.createLayout (text, (float) juce::jmax (1, fieldWidth - (SideBar::controlHeight - lineHeight)));
    const auto messageLines = juce::jlimit (1, History::messageLines, layout.getNumLines());
    const auto messageHeight = SideBar::controlHeight + lineHeight * (messageLines - 1);
    messageField->setBounds (
        inField (area.removeFromTop (messageHeight + SideBar::inputRowHeight - SideBar::controlHeight), messageHeight));

    auto saveRow = inField (area.removeFromTop (SideBar::buttonRowHeight), SideBar::controlHeight);
    saveMenuButton.setBounds (saveRow.removeFromRight (History::saveMenuWidth));
    saveRow.removeFromRight (1); // a hairline between the two parts
    saveButton.setBounds (saveRow);

    // The branch's newer versions, said under it, and the button that takes them in, across the row.
    if (newerText.isVisible())
        newerText.setBounds (area.removeFromTop (History::noteHeight * 3)
                                 .withTrimmedLeft (SideBar::fieldLeft - newerText.getBorderSize().getLeft())
                                 .withTrimmedRight (SideBar::fieldRight));
    else
        newerText.setBounds ({});

    if (newerButton.isVisible())
        newerButton.setBounds (inField (area.removeFromTop (SideBar::buttonRowHeight), SideBar::controlHeight));
    else
        newerButton.setBounds ({});

    // The room the history takes, at the foot of the view.
    if (roomText.isVisible())
        roomText.setBounds (
            area.removeFromBottom (controlHeight).withTrimmedLeft (SideBar::fieldLeft - roomText.getBorderSize().getLeft()));

    // The changes, as many rows as they have while open (up to half of what is left), then the history.
    const auto listsRoom = area.getHeight() / 2;

    changesSection->setBounds (area.removeFromTop (changesSection->getPreferredHeight()));
    const auto changesOpen = changesSection->getToggleState();

    if (doneButton.isVisible() && changesOpen)
    {
        auto buttons = inField (area.removeFromTop (SideBar::buttonRowHeight), SideBar::controlHeight);
        doneButton.setBounds (buttons.removeFromRight (juce::jmin (buttons.getWidth(), History::buttonWidth)));
    }

    if (cancelButton.isVisible() && changesOpen)
    {
        // Merge and Cancel while a merge's lines show; Cancel alone while it waits for its version.
        auto buttons = inField (area.removeFromTop (SideBar::buttonRowHeight), SideBar::controlHeight);
        cancelButton.setBounds (buttons.removeFromRight (juce::jmin (buttons.getWidth() / 2, History::buttonWidth)));
        buttons.removeFromRight (Space::xs);

        if (mergeButton.isVisible())
            mergeButton.setBounds (buttons.removeFromRight (juce::jmin (buttons.getWidth(), History::buttonWidth)));
    }

    for (auto* button : { &doneButton, &mergeButton, &cancelButton })
        if (! changesOpen)
            button->setBounds ({});

    // A note in the group, where its rows' names would be.
    if (emptyText.isVisible() && changesOpen)
        emptyText.setBounds (area.removeFromTop (History::noteHeight + (shown.merging ? History::noteHeight : 0))
                                 .withTrimmedLeft (History::rowText - emptyText.getBorderSize().getLeft())
                                 .withTrimmedRight (SideBar::fieldRight));
    else
        emptyText.setBounds ({});

    const auto rows = changesOpen ? getNumChanges() : 0;
    const auto listHeight = juce::jmin (juce::jmax (listsRoom, History::changeRowHeight), rows * History::changeRowHeight);
    changesList.setBounds (rows == 0 ? juce::Rectangle<int>() : area.removeFromTop (listHeight));

    // Undo History at the foot, its rows (while open) up to a third of what is left, then the history above it.
    const auto placeAtFoot = [&area] (SectionHeader& section, juce::ListBox& list, int numRows)
    {
        if (! section.isVisible())
        {
            section.setBounds ({});
            list.setBounds ({});
            return;
        }

        const auto footRows = section.getToggleState() ? numRows : 0;
        const auto height =
            footRows == 0 ? 0
                          : juce::jmin (juce::jmax (History::changeRowHeight, area.getHeight() / 3), footRows * History::changeRowHeight);
        list.setBounds (footRows == 0 ? juce::Rectangle<int>() : area.removeFromBottom (height));
        section.setBounds (area.removeFromBottom (section.getPreferredHeight()));
    };

    placeAtFoot (*undoSection, undoList, getNumUndoRows());

    historySection->setBounds (area.removeFromTop (historySection->getPreferredHeight()));
    historyList.setBounds (historySection->getToggleState() ? area : juce::Rectangle<int>());
}
} // namespace phazite::ui
