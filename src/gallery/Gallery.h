// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "Pages.h"
#include "ThemeWatcher.h"

#include "ui/components/ModalCard.h"
#include "ui/theme/LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace phazite::gallery
{
// The gallery's window's content: a menu bar (File: Open Tokens Folder...), the theme and the scale to show it in, the list
// of pages at the left and the page chosen, and a bar at the foot that says what is wrong in a theme file while something
// is. The theme files are watched (ThemeWatcher): a colour saved in one shows at once.
class Gallery : public juce::Component,
                private juce::MenuBarModel,
                private juce::ListBoxModel
{
public:
    Gallery (ui::LookAndFeel&, const juce::File& tokensFolder);
    ~Gallery() override;

    void showPage (int index);
    int getPageShown() const noexcept { return pageShown; }

    // The smoke test's: every page in every theme, laid out and painted into an image once, off screen. False if one
    // couldn't be painted, a theme file in the tokens folder has a mistake, or a button on a page declares no intent.
    bool paintEveryPage();

    // The buttons on the pages, shown or hidden, that paintEveryPage() found declaring neither an intent
    // (ui::setButtonIntent()) nor a tab's role, each by its path as ui::findButtonsWithoutIntent() gives it (its
    // page's title, then the titles of what it is in, else their names, else their classes): a look draws a button's
    // key by its intent (ui/theme/Materials.h), so such a button would show a key the window's buttons of its kind
    // don't, as the window's own test refuses (tests/ButtonIntentTests.cpp).
    juce::StringArray getButtonsWithoutIntent() const { return buttonsWithoutIntent; }

    juce::StringArray getMistakes() const { return watcher.getMistakes(); }

    // The modal card over the gallery (ui/components/ModalCard.h), as the app shows its settings in one, with a line of text
    // in it; Close, Escape or a press around it takes it away.
    void showModalCard();

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;

private:
    ui::LookAndFeel& look;
    const juce::File sourceFolder; // the repository's resources/design, which the gallery was built from
    ThemeWatcher watcher;
    juce::MenuBarComponent menuBar;
    juce::ComboBox themeList, scaleList;
    juce::Label folderLabel;
    juce::ListBox pageList;
    juce::Viewport viewport;
    std::unique_ptr<Page> page;
    int pageShown = -1;
    juce::Label mistakeBar;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<ui::ModalCard> modal;
    juce::StringArray buttonsWithoutIntent;

    void closeModalCard();
    void setTheme (ui::ThemeName);
    void themeFilesChanged();
    void chooseTokensFolder();
    void watchFolder (const juce::File&);
    void layOutPage();

    // juce::MenuBarModel
    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex (int, const juce::String&) override;
    void menuItemSelected (int itemID, int) override;

    // juce::ListBoxModel
    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void selectedRowsChanged (int lastRowSelected) override;
};
} // namespace phazite::gallery
