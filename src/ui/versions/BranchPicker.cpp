// SPDX-License-Identifier: AGPL-3.0-or-later
#include "BranchPicker.h"
#include "VersionsView.h"
#include "model/project/ProjectContext.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>

#include <PhaziteText/model-versions.h>
#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-versions.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::versions::branchPicker;
namespace shared = ::phazite::text::ui::versions::shared;

//==============================================================================
// A version's name and note, edited: Enter starts a new line and Ctrl+Enter keeps them, as in the Versions view's field.
class BranchPicker::MessageField : public juce::TextEditor
{
public:
    std::function<void()> onKeep;

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::commandModifier, 0) && onKeep != nullptr)
        {
            onKeep();
            return true;
        }

        return juce::TextEditor::keyPressed (key);
    }
};

namespace
{
    // How tall the message's field is, in lines, editing one.
    constexpr int messageLines = 4;

    // What a row says, with one more thing said of it after it.
    juce::String withClause (const juce::String& said, const juce::String& more)
    {
        return shared::clause (said, more);
    }
} // namespace

BranchPicker::BranchPicker (CommandBridge& bridge, ProjectContext& projectContext, Mode m)
    : commands (bridge),
      context (projectContext),
      mode (m),
      version (m == Mode::message ? getSelectedVersion (projectContext) : juce::String()),
      list (words::listTitle, this)
{
    const auto current = getCurrentBranch (context);
    const auto titles = [this, &current]() -> std::pair<juce::String, juce::String>
    {
        switch (mode)
        {
            case Mode::rename:
                return { words::titles::rename, words::prompts::rename };
            case Mode::merge:
                return { words::titles::merge, current.has_value() ? juce::String (words::prompts::mergeInto (current->name))
                                                                   : juce::String (words::prompts::merge) };
            case Mode::remove:
                return { words::titles::remove, words::prompts::remove };
            case Mode::message:
                return { words::titles::message, words::prompts::message };
            case Mode::recover:
                return { words::titles::recover, words::prompts::recover };
            case Mode::pick:
            default:
                return { words::listTitle, words::prompts::pick };
        }
    }();

    setTitle (titles.first);
    searchField.setTitle (mode == Mode::pick ? juce::String (words::searchTitle) : titles.second);
    searchField.setTextToShowWhenEmpty (titles.second, getPalette (*this).textMuted);
    searchField.setFont (juce::FontOptions (TextSize::body)); // as VS Code's quick input
    searchField.addListener (this);
    searchField.setWantsKeyboardFocus (true);
    searchField.onNavigationKey = [this] (const juce::KeyPress& key) { return moveSelection (key); };

    // Renaming: the name as it is, to type over.
    if (mode == Mode::rename && current.has_value())
    {
        searchField.setText (current->name, false);
        searchField.selectAll();
    }

    // Renaming a version: the field holds its name and note, its first line the name and the rest the note, as the view's
    // field does.
    if (mode == Mode::message)
    {
        messageField = std::make_unique<MessageField>();
        messageField->setTitle (titles.second);
        messageField->setMultiLine (true, true);
        messageField->setReturnKeyStartsNewLine (true);
        messageField->setScrollbarsShown (true);
        messageField->setFont (juce::FontOptions (TextSize::body));
        messageField->addListener (this);
        messageField->onKeep = [this] { choose (0); };

        for (const auto& info : getVersions (context))
        {
            if (info.id == version)
            {
                messageField->setText (info.hasOwnName          ? info.name + (info.note.isNotEmpty() ? "\n" + info.note : juce::String())
                                       : info.note.isNotEmpty() ? "\n" + info.note
                                                                : juce::String(),
                                       false);
                messageField->setTextToShowWhenEmpty (info.summary, getPalette (*this).textMuted);
            }
        }

        messageField->selectAll();
        addAndMakeVisible (*messageField);
    }
    else
    {
        addAndMakeVisible (searchField);
    }

    // The confirmation before deleting what only a branch holds.
    askToDelete = [] (juce::Component* over, const juce::String& title, const juce::String& message, std::function<void()> onYes)
    {
        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                          .withTitle (title)
                                          .withMessage (message)
                                          .withButton (words::deleting::deleteBranch, 1)
                                          .withButton (::phazite::text::ui::components::buttons::cancel, 0)
                                          .withAssociatedComponent (over),
                                      [yes = std::move (onYes)] (int chosen)
                                      {
                                          if (chosen == 1)
                                              yes();
                                      });
    };

    list.setRowHeight (Popup::pickerRowHeight);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (list);

    updateRows();
    const auto fieldHeight = mode == Mode::message ? controlHeight * messageLines : controlHeight;
    const auto shownRows = mode == Mode::rename || mode == Mode::message ? 1 : Popup::pickerRows;
    setSize (Popup::pickerWidth, fieldHeight + Space::s + Popup::pickerRowHeight * shownRows + Space::s * 2);
}

BranchPicker::~BranchPicker() = default;

juce::TextEditor& BranchPicker::getSearchField() noexcept
{
    return messageField != nullptr ? static_cast<juce::TextEditor&> (*messageField) : searchField;
}

void BranchPicker::show (CommandBridge& bridge, ProjectContext& projectContext, juce::Component& anchor, Mode mode)
{
    auto picker = std::make_unique<BranchPicker> (bridge, projectContext, mode);
    auto* field = &picker->getSearchField();
    picker->owner = anchor.getTopLevelComponent();

    auto* topLevel = anchor.getTopLevelComponent();
    auto& box =
        juce::CallOutBox::launchAsynchronously (std::move (picker), topLevel->getLocalArea (&anchor, anchor.getLocalBounds()), topLevel);
    box.setArrowSize (0.0f); // a list that hangs from what opened it, as VS Code's quick input, without an arrow

    if (findWindowForPopups (anchor) != nullptr)
        FrostedGlass::putBehind (box, FrostedGlass::Shape::outlined, false); // on frosted glass, as VS Code's quick input

    // Type straight away, once the call-out is on screen.
    juce::MessageManager::callAsync (
        [safeField = juce::Component::SafePointer<juce::TextEditor> (field)]
        {
            if (safeField != nullptr)
                safeField->grabKeyboardFocus();
        });
}

void BranchPicker::resized()
{
    auto area = getLocalBounds().reduced (Space::s);
    getSearchField().setBounds (area.removeFromTop (mode == Mode::message ? controlHeight * messageLines : controlHeight));
    area.removeFromTop (Space::s);
    list.setBounds (area);
}

void BranchPicker::addBranchRows (Row::Kind kind, const juce::String& typed)
{
    // The other branches whose names have what was typed, each with its last version and when it was saved; merging, how many
    // of its versions the current branch doesn't have, and not one that has none; deleting, not one a merge under way needs.
    const auto current = getCurrentBranch (context);
    const auto versions = getVersions (context);
    const auto now = juce::Time::getCurrentTime();

    for (const auto& branch : getBranches (context))
    {
        if ((current.has_value() && branch.id == current->id) || (typed.isNotEmpty() && ! branch.name.containsIgnoreCase (typed)))
            continue;

        const auto head = std::find_if (versions.begin(), versions.end(), [&branch] (const VersionInfo& v) { return v.id == branch.head; });
        const auto last = head != versions.end()
                              ? juce::String (words::rows::nameAndWhen (head->name, VersionsView::describeWhen (head->saved, now)))
                              : juce::String (words::rows::noVersions);
        Row row { kind, branch, branch.name, last, false, true, {} };

        if (kind == Row::Kind::merge)
        {
            const auto toMerge = countCommitsToMerge (context, branch.id);
            row.enabled = canMergeBranch (context, branch.id);
            row.about = toMerge == 0 ? juce::String (words::rows::nothingToMerge) : juce::String (words::rows::toMerge (toMerge, last));
        }
        else
        {
            row.enabled = canDeleteBranch (context, branch.id);
        }

        rows.push_back (std::move (row));
    }
}

juce::String BranchPicker::describeOn (juce::Time when, juce::Time now)
{
    // As the history says when a version was saved: within the hour and the day as how long ago; within the week its day;
    // else its date.
    const auto said = VersionsView::describeWhen (when, now);
    const auto elapsed = now - when;

    if (elapsed.inMinutes() < 1.0)
        return ::phazite::text::model::versions::ago::justNow; // as the versions say it

    return elapsed.inHours() < 24.0 ? words::times::ago (said) : words::times::on (said);
}

juce::String BranchPicker::describeLost (const LostVersionsInfo& lost, juce::Time now)
{
    const auto on = describeOn (lost.time, now);

    // Why and when they left, then the branch they left (unless that was said), then how many where more than one, each after
    // a comma.
    const auto fromBranch = [&lost] (const juce::String& said)
    { return lost.branch.isNotEmpty() ? withClause (said, words::lost::fromBranch (lost.branch)) : said; };
    const auto withCount = [&lost] (const juce::String& said)
    { return lost.numVersions > 1 ? withClause (said, words::lost::versions (lost.numVersions)) : said; };

    if (lost.why == "delete")
    {
        const auto deleted =
            withCount (words::lost::deleted (lost.branch.isNotEmpty() ? lost.branch : juce::String (words::lost::aBranch), on));
        return lost.withSong ? withClause (deleted, words::lost::withChanges) : deleted;
    }

    if (lost.why == "undo")
        return withCount (fromBranch (words::lost::undone (on)));

    if (lost.why == "reset")
        return withCount (fromBranch (words::lost::resetAway (on)));

    if (lost.why == "found")
        return withCount (fromBranch (words::lost::found));

    return withCount (words::lost::left (lost.branch.isNotEmpty() ? lost.branch : juce::String (words::lost::itsBranch), on));
}

void BranchPicker::addLostRows (const juce::String& typed)
{
    // Each line that can come back, newest first: its last version's name (or, for a deleted branch's song alone, the
    // branch's), and when and why it left.
    const auto now = juce::Time::getCurrentTime();

    for (const auto& lost : getLostVersions (context))
    {
        Row row;
        row.kind = Row::Kind::recover;
        row.lost = lost.key;
        row.name =
            lost.numVersions > 0 || lost.lastName.isEmpty() ? lost.lastName : juce::String (words::rows::changesLeftOn (lost.branch));
        row.about = describeLost (lost, now);

        if (typed.isEmpty() || row.name.containsIgnoreCase (typed) || row.about.containsIgnoreCase (typed))
            rows.push_back (std::move (row));
    }
}

void BranchPicker::updateRows()
{
    rows.clear();
    const auto typed = getSearchField().getText().trim();
    const auto name = toBranchName (typed); // as a branch keeps it
    const auto current = getCurrentBranch (context);
    const auto branches = getBranches (context);
    const auto isTaken = [&branches, &name] (const juce::String& except)
    {
        return std::any_of (branches.begin(), branches.end(),
                            [&] (const BranchInfo& branch) { return branch.id != except && branch.name.equalsIgnoreCase (name); });
    };

    const auto finish = [this] (int selected)
    {
        list.updateContent();
        list.selectRow (selected);
        list.repaint();
    };

    if (mode == Mode::message)
    {
        // The one row: the name kept, as typed (an empty first line leaves the version named by what it changed).
        const auto versions = getVersions (context);
        const auto exists = std::any_of (versions.begin(), versions.end(), [this] (const VersionInfo& info) { return info.id == version; });
        Row row { Row::Kind::message, {}, words::titles::message, {}, false, exists, {} };
        row.about = formatKey (juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::commandModifier, 0).getTextDescription())
                        // not user text: the key's name in JUCE's description, which the table's takes the place of
                        .replace ("Return", juce::String (shared::enterKey));
        rows.push_back (std::move (row));
        finish (0);
        return;
    }

    if (mode == Mode::rename)
    {
        // The one row: the name typed, which no other branch may have.
        if (current.has_value())
        {
            const auto taken = isTaken (current->id);
            Row row { Row::Kind::rename, *current, {}, {}, false, name.isNotEmpty() && ! taken && name != current->name, {} };
            row.name =
                name.isEmpty() ? juce::String (words::rows::typeNewName) : juce::String (words::rows::renameTo (current->name, name));
            row.about = taken ? juce::String (words::rows::nameTaken) : juce::String();
            rows.push_back (std::move (row));
        }

        finish (0);
        return;
    }

    if (mode == Mode::merge || mode == Mode::remove || mode == Mode::recover)
    {
        if (mode == Mode::recover)
            addLostRows (typed);
        else
            addBranchRows (mode == Mode::merge ? Row::Kind::merge : Row::Kind::remove, typed);

        // Enter takes the first one that can be.
        const auto first = std::find_if (rows.begin(), rows.end(), [] (const Row& row) { return row.enabled; });
        finish (first != rows.end() ? (int) std::distance (rows.begin(), first) : 0);
        return;
    }

    // Create new branch, as VS Code's first item, named as typed, unless a branch has that name: Enter on its name switches
    // to it instead.
    if (! isTaken ({}))
    {
        const auto last = getLastVersion (context);
        Row row {
            Row::Kind::newBranch, {}, {}, {}, false, last.has_value() && ! isSavingVersion (context) && ! isReadingVersions (context), {}
        };
        row.name = name.isEmpty() ? juce::String (words::rows::createNew) : juce::String (words::rows::createNamed (name));
        row.about = last.has_value() ? juce::String (words::rows::fromSong) : juce::String (words::rows::noVersion);
        rows.push_back (std::move (row));
    }

    // The branches whose names have what was typed, the one the song is on first.
    const auto versions = getVersions (context);
    const auto now = juce::Time::getCurrentTime();
    auto ordered = branches;
    std::stable_partition (ordered.begin(), ordered.end(),
                           [&current] (const BranchInfo& branch) { return current.has_value() && branch.id == current->id; });
    auto firstMatch = -1;

    for (const auto& branch : ordered)
    {
        if (typed.isNotEmpty() && ! branch.name.containsIgnoreCase (typed) && ! branch.name.containsIgnoreCase (name))
            continue;

        const auto isCurrent = current.has_value() && branch.id == current->id;
        Row row { Row::Kind::branch, branch, branch.name, {}, isCurrent, isCurrent || canSwitchBranch (context), {} };

        if (isCurrent)
        {
            const auto changes = countChanges (context);
            row.about = changes == 0 ? juce::String (words::rows::current) : juce::String (words::rows::currentWithChanges (changes));
        }
        else
        {
            const auto head =
                std::find_if (versions.begin(), versions.end(), [&branch] (const VersionInfo& v) { return v.id == branch.head; });
            row.about = head != versions.end()
                            ? juce::String (words::rows::nameAndWhen (head->name, VersionsView::describeWhen (head->saved, now)))
                            : juce::String (words::rows::noVersions);

            // Why not, where the song's branch isn't in the folder (Create Branch above is the way on).
            if (const auto inShort = whyNotSwitchBranchInShort (context); inShort.isNotEmpty())
                row.about = inShort;
        }

        if (firstMatch < 0)
            firstMatch = (int) rows.size();

        rows.push_back (std::move (row));
    }

    // What Enter does: with a name typed, the first branch it matches, else the new branch; with none, the new branch.
    finish (typed.isNotEmpty() && firstMatch >= 0 ? firstMatch : 0);
}

bool BranchPicker::moveSelection (const juce::KeyPress& key)
{
    // The search field keeps the focus; the arrow keys move through the list.
    const auto row = list.getSelectedRow();

    if (key == juce::KeyPress::downKey)
    {
        list.selectRow (juce::jmin (row + 1, (int) rows.size() - 1));
        return true;
    }

    if (key == juce::KeyPress::upKey)
    {
        list.selectRow (juce::jmax (row - 1, 0));
        return true;
    }

    return false;
}

void BranchPicker::choose (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) rows.size()) || ! rows[(size_t) index].enabled)
        return;

    // Closing deletes this picker, so take what is needed first; then act once it has gone (the keyboard back with the
    // window), as the command palette runs its command.
    const auto row = rows[(size_t) index];
    const auto typed = getSearchField().getText().trim();
    const auto message = getSearchField().getText();
    const auto renamed = version;
    const auto ask = askToDelete;
    const auto window = owner;
    auto& bridge = commands;
    auto& projectContext = context;
    close();

    juce::MessageManager::callAsync (
        [&bridge, &projectContext, row, typed, message, renamed, ask, window]
        {
            switch (row.kind)
            {
                case Row::Kind::newBranch:
                    // From Now, named as typed; nothing renamed if it couldn't be made.
                    selectVersion (projectContext, {});
                    newBranchNamed (projectContext, typed);
                    break;

                case Row::Kind::branch:
                    if (! row.current)
                    {
                        selectBranch (projectContext, row.branch.id);
                        bridge.invoke ("version.switchBranch");
                    }

                    break;

                case Row::Kind::rename:
                    renameBranch (projectContext, row.branch.id, typed);
                    break;

                case Row::Kind::merge:
                    // Once the plug-ins that said they changed have given their states, as version.merge's command is
                    // (ProjectContext::withPluginStates(); known bug 166): its clashes are found against what they have now.
                    projectContext.withPluginStates (
                        [&projectContext, id = row.branch.id] (bool go)
                        {
                            if (go)
                                mergeBranch (projectContext, id);
                        });
                    break;

                case Row::Kind::remove:
                {
                    // At once while nothing goes with it but its name; else after the question.
                    const auto id = row.branch.id;

                    if (const auto goes = describeBranchDeletion (projectContext, id); goes.isEmpty() || ask == nullptr)
                        deleteBranch (projectContext, id);
                    else
                        ask (window.getComponent(), words::deleting::question (row.branch.name), goes,
                             [&projectContext, id] { deleteBranch (projectContext, id); });

                    break;
                }

                case Row::Kind::message:
                    // Its first line the name, the lines after it the note.
                    editVersionMessage (projectContext, renamed, message.upToFirstOccurrenceOf ("\n", false, false).trim(),
                                        message.fromFirstOccurrenceOf ("\n", false, false).trim());
                    break;

                case Row::Kind::recover:
                    recoverLostVersions (projectContext, row.lost);
                    break;
            }
        });
}

void BranchPicker::close()
{
    if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
        box->dismiss();
}

void BranchPicker::paintListBoxItem (int index, juce::Graphics& g, int width, int height, bool selected)
{
    if (! juce::isPositiveAndBelow (index, (int) rows.size()))
        return;

    const auto& p = getPalette (*this);
    const auto& row = rows[(size_t) index];
    auto area = juce::Rectangle<int> (width, height);

    if (selected)
    {
        g.setColour (p.accent);
        g.fillRoundedRectangle (area.toFloat().reduced (1.0f), cornerRadius);
    }

    const auto alpha = row.enabled ? 1.0f : 0.5f;
    const auto textColour = (selected ? p.textOnAccent : p.text).withMultipliedAlpha (alpha);
    const auto mutedColour = (selected ? p.textOnAccent : p.textMuted).withMultipliedAlpha (alpha);
    area.reduce (Space::s, 0);

    // Its icon: a plus for a new branch, a pencil for a name or a message, else the branch's in its color; and a tick on the
    // one the song is on.
    const auto iconArea = [&area] (bool fromLeft)
    {
        const auto column =
            fromLeft ? area.removeFromLeft ((int) Popup::pickerIconSize) : area.removeFromRight ((int) Popup::pickerIconSize);
        return column.toFloat().withSizeKeepingCentre (Popup::pickerIconSize, Popup::pickerIconSize);
    };

    const auto isBranch = row.kind == Row::Kind::branch || row.kind == Row::Kind::merge || row.kind == Row::Kind::remove;
    auto& icon = row.kind == Row::Kind::newBranch                                  ? plusIcon
                 : row.kind == Row::Kind::rename || row.kind == Row::Kind::message ? nameIcon
                                                                                   : branchIcon;
    icon.draw (g, iconArea (true),
               isBranch && ! selected ? getTrackHue (row.branch.colour, *this).withMultipliedAlpha (alpha) : textColour);
    area.removeFromLeft (Space::s);

    if (row.current)
    {
        checkIcon.draw (g, iconArea (false), textColour);
        area.removeFromRight (Space::s);
    }

    // Its name, then what it holds, muted.
    g.setColour (textColour);
    g.setFont (juce::FontOptions (TextSize::body, row.current ? juce::Font::bold : juce::Font::plain));
    const auto nameWidth =
        juce::jmin (area.getWidth(), juce::roundToInt (juce::TextLayout::getStringWidth (g.getCurrentFont(), row.name)) + Space::m);
    g.drawText (row.name, area.removeFromLeft (nameWidth), juce::Justification::centredLeft, true);

    g.setColour (mutedColour);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (row.about, area, juce::Justification::centredLeft, true);
}

juce::String BranchPicker::getNameForRow (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) rows.size()))
        return {};

    const auto& row = rows[(size_t) index];
    if (row.about.isEmpty())
        return row.enabled ? row.name : juce::String (words::rowNames::notNow (row.name));

    return row.enabled ? juce::String (words::rowNames::withAbout (row.name, row.about))
                       : juce::String (words::rowNames::withAboutNotNow (row.name, row.about));
}
} // namespace phazite::ui
