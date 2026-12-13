// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CleanUpPanel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-project.h>
#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;

namespace
{
    constexpr int buttonWidth = 96; // as the export window's
} // namespace

CleanUpPanel::CleanUpPanel (ProjectContext& c, Removal r)
    : context (c),
      removal (r),
      finder (c),
      list (::phazite::text::ui::project::projectView::titles::unusedAudioFiles, this), // the Project view's

      deleteButton (buttons::deleteIt),
      cancelButton (buttons::cancel)
{
    setTitle (words::cleanUpPanel::titles::cleanUpUnusedAudio);
    title.setText (words::cleanUpPanel::labels::audioFilesNoSong, juce::dontSendNotification);
    title.setFont (juce::FontOptions (TextSize::heading, juce::Font::bold));
    summary.setFont (juce::FontOptions (TextSize::body));
    summary.setJustificationType (juce::Justification::topLeft);
    setThemeColour (summary, juce::Label::textColourId, &Palette::textMuted);
    list.setTitle (list.getName());
    list.setRowHeight (controlHeight);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setTooltip (words::cleanUpPanel::tooltips::filesInTheProjects);
    setButtonIntent (deleteButton, ButtonIntent::act);
    deleteButton.setTooltip (words::cleanUpPanel::tooltips::movesTheTickedFiles);
    deleteButton.onClick = [this] { deleteTicked(); };
    setButtonIntent (cancelButton, ButtonIntent::act);
    cancelButton.onClick = [this] { close(); };

    for (auto* component : std::initializer_list<juce::Component*> { &title, &summary, &list, &deleteButton, &cancelButton })
        addAndMakeVisible (component);

    finder.onFound = [this] { showFound(); };
    finder.find();
    refreshSummary();
    setSize (width, height);
}

void CleanUpPanel::showFound()
{
    // What the look found, or nothing while it can't say which are unused.
    const auto& found = finder.getFound();
    files = found.has_value() && found->unreadable.isEmpty() ? found->files : std::vector<UnusedAudioFile>();
    ticked.assign (files.size(), true);
    list.updateContent();
    list.repaint();
    refreshSummary();
}

juce::String CleanUpPanel::describeFile (int row) const
{
    if (! juce::isPositiveAndBelow (row, getNumFiles()))
        return {};

    const auto& file = files[(size_t) row];
    namespace said = words::cleanUpPanel::rows;
    const auto size = juce::File::descriptionOfSizeInBytes (file.size);
    return ticked[(size_t) row] ? said::toDelete (file.name, size) : said::kept (file.name, size);
}

bool CleanUpPanel::isTicked (int row) const
{
    return juce::isPositiveAndBelow (row, getNumFiles()) && ticked[(size_t) row];
}

void CleanUpPanel::setTicked (int row, bool tick)
{
    if (! juce::isPositiveAndBelow (row, getNumFiles()))
        return;

    ticked[(size_t) row] = tick;
    list.repaintRow (row);
    refreshSummary();
}

void CleanUpPanel::refreshSummary()
{
    juce::int64 size = 0;
    auto count = 0;

    for (size_t i = 0; i < files.size(); ++i)
    {
        if (ticked[i])
        {
            size += files[i].size;
            ++count;
        }
    }

    // While it looks, or why it can't; what it found; and that what a version or an automatic save still plays is kept, which a
    // file once saved in a version always is (model/project/UnusedAudio.h).
    const auto& found = finder.getFound();
    const auto why = getWhyNotCleanUpAudio (context);
    namespace status = words::cleanUpPanel::status;
    juce::String said;

    if (finder.isDeleting())
        said = juce::String (status::deleting (count));
    else if (found.has_value() && ! found->unreadable.isEmpty())
        said = juce::String (status::unreadable (found->unreadable.joinIntoString ("; ")));
    else if (finder.isLooking() || (! found.has_value() && why.isEmpty()))
        said = juce::String (status::looking);
    else if (! found.has_value())
        said = why;
    else if (files.empty())
        said = juce::String (status::noneUnused);
    else
        said = juce::String (status::ticked (count, (int) files.size(), juce::File::descriptionOfSizeInBytes (size)));

    summary.setText (done.isNotEmpty() ? juce::String (status::then (done, said)) : said, juce::dontSendNotification);
    deleteButton.setEnabled (count > 0 && ! finder.isLooking() && ! finder.isDeleting() && why.isEmpty());
}

void CleanUpPanel::deleteTicked()
{
    juce::Array<juce::File> toDelete;

    for (size_t i = 0; i < files.size(); ++i)
        if (ticked[i])
            toDelete.add (files[i].file);

    // On the finder's thread, the window held meanwhile (model/project/UnusedAudio.h); said here once done.
    finder.deleteUnused (context, toDelete, removal, [this] (UnusedAudioFinder::Deleted deleted) { showDeleted (deleted); });
    refreshSummary();
}

void CleanUpPanel::showDeleted (const UnusedAudioFinder::Deleted& deleted)
{
    namespace status = words::cleanUpPanel::status;
    const auto moved =
        removal == Removal::toRecycleBin ? juce::String (status::moved (deleted.count)) : juce::String (status::deleted (deleted.count));
    done = deleted.count == 0 && deleted.refused.isNotEmpty() ? deleted.refused
           : deleted.refused.isNotEmpty()                     ? juce::String (status::then (moved, deleted.refused))
                                                              : moved;
    cancelButton.setButtonText (buttons::close);
    files.clear();
    ticked.clear();
    list.updateContent();
    finder.find(); // what is left, shown once found
    refreshSummary();
}

void CleanUpPanel::close()
{
    if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState (0); // which deletes it
}

void CleanUpPanel::paintListBoxItem (int row, juce::Graphics& g, int rowWidth, int rowHeight, bool selected)
{
    if (! juce::isPositiveAndBelow (row, getNumFiles()))
        return;

    const auto& p = getPalette (*this);
    auto area = juce::Rectangle<int> (rowWidth, rowHeight);

    if (selected)
    {
        g.setColour (p.accent.withAlpha (selectionWash));
        g.fillRect (area);
    }

    area.reduce (Space::s, 0);
    const auto box = area.removeFromLeft (rowHeight);
    getLookAndFeel().drawTickBox (g, *this, (float) box.getX(), (float) box.getY() + (float) Space::xs, (float) box.getWidth() - Space::s,
                                  (float) box.getHeight() - Space::s, ticked[(size_t) row], true, false, false);

    const auto& file = files[(size_t) row];
    const auto size = juce::File::descriptionOfSizeInBytes (file.size);
    g.setFont (juce::FontOptions (TextSize::small));
    g.setColour (p.textMuted);
    g.drawText (size, area.removeFromRight (juce::roundToInt (juce::TextLayout::getStringWidth (g.getCurrentFont(), size)) + Space::s),
                juce::Justification::centredRight, false);
    g.setFont (juce::FontOptions (TextSize::body));
    g.setColour (p.text);
    g.drawText (file.name, area, juce::Justification::centredLeft, true);
}

void CleanUpPanel::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    setTicked (row, ! isTicked (row));
}

void CleanUpPanel::returnKeyPressed (int row)
{
    setTicked (row, ! isTicked (row));
}

void CleanUpPanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void CleanUpPanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);
    title.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::s);
    auto buttons = area.removeFromBottom (controlHeight);
    cancelButton.setBounds (buttons.removeFromRight (buttonWidth));
    buttons.removeFromRight (Space::s);
    deleteButton.setBounds (buttons.removeFromRight (buttonWidth));
    area.removeFromBottom (Space::m);
    summary.setBounds (area.removeFromBottom (controlHeight * 2));
    area.removeFromBottom (Space::s);
    list.setBounds (area);
}
} // namespace phazite::ui
