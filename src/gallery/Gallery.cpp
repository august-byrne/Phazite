// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Gallery.h"

#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"

#include <algorithm>
#include <array>

namespace phazite::gallery
{
namespace
{
    using ui::everyTheme;
    constexpr std::array<float, 4> scales { 1.0f, 1.25f, 1.5f, 2.0f };

    enum MenuItem
    {
        openFolderItem = 1,
        repositoryFolderItem,
        reloadItem,
        quitItem
    };
} // namespace

Gallery::Gallery (ui::LookAndFeel& lookToUse, const juce::File& tokensFolder)
    : look (lookToUse),
      sourceFolder (tokensFolder),
      menuBar (this)
{
    menuBar.setTitle ("Menu bar");
    addAndMakeVisible (menuBar);

    themeList.setTitle ("Theme");
    themeList.addItemList ({ "Dark", "Light", "High contrast", "Porcelain dark", "Porcelain light", "Slate dark", "Slate light" }, 1);
    themeList.setSelectedId (1 + (int) look.getTheme(), juce::dontSendNotification);
    themeList.onChange = [this] { setTheme ((ui::ThemeName) (themeList.getSelectedId() - 1)); };
    addAndMakeVisible (themeList);

    scaleList.setTitle ("Scale");

    for (size_t i = 0; i < scales.size(); ++i)
        scaleList.addItem (juce::String (juce::roundToInt (scales[i] * 100.0f)) + " %", (int) i + 1);

    scaleList.setSelectedId (1, juce::dontSendNotification);
    scaleList.onChange = [this] { juce::Desktop::getInstance().setGlobalScaleFactor (scales[(size_t) scaleList.getSelectedId() - 1]); };
    addAndMakeVisible (scaleList);

    ui::setThemeColour (folderLabel, juce::Label::textColourId, &ui::Palette::textMuted);
    addAndMakeVisible (folderLabel);

    pageList.setTitle ("Pages");
    pageList.setRowHeight (ui::ListRow::height);
    pageList.setModel (this);
    addAndMakeVisible (pageList);

    viewport.setScrollBarsShown (true, true); // each where it is needed: sideways for a page wider than the window (Controls)
    addAndMakeVisible (viewport);

    mistakeBar.setTitle ("Mistakes in the theme files");
    ui::setThemeColour (mistakeBar, juce::Label::textColourId, &ui::Palette::danger);
    ui::setThemeColour (mistakeBar, juce::Label::backgroundColourId, &ui::Palette::surfaceRaised);
    mistakeBar.setJustificationType (juce::Justification::centredLeft);
    addChildComponent (mistakeBar);

    watcher.onChange = [this] { themeFilesChanged(); };
    watchFolder (tokensFolder);
    pageList.selectRow (0);
}

Gallery::~Gallery()
{
    closeModalCard();
    watcher.onChange = nullptr;
    pageList.setModel (nullptr);
    menuBar.setModel (nullptr);
}

void Gallery::showPage (int index)
{
    const auto& pages = getPages();

    if (index < 0 || index >= (int) pages.size())
        return;

    pageShown = index;
    viewport.setViewedComponent (nullptr, false);
    page = pages[(size_t) index].make();
    page->setTitle (pages[(size_t) index].name);
    viewport.setViewedComponent (page.get(), false);
    ui::refreshTheme (*page); // what the page set from a palette as it was made (an empty field's text) in the theme shown
    viewport.setViewPosition (0, 0);
    layOutPage();

    if (pageList.getSelectedRow() != index)
        pageList.selectRow (index);
}

bool Gallery::paintEveryPage()
{
    const auto themeBefore = look.getTheme();

    // The theme list names every theme, in ThemeName's order (its ids are a theme's number and one).
    auto painted = themeList.getNumItems() == (int) std::size (everyTheme);
    buttonsWithoutIntent.clear();

    for (const auto theme : everyTheme)
    {
        setTheme (theme);

        for (int index = 0; index < (int) getPages().size(); ++index)
        {
            showPage (index);
            const auto window = createComponentSnapshot (getLocalBounds());
            const auto whole = page->createComponentSnapshot (page->getLocalBounds());
            painted = painted && window.isValid() && whole.isValid() && page->getHeight() > 0;

            // A page makes the same buttons in every theme: walked in the first.
            if (theme == everyTheme[0])
                ui::findButtonsWithoutIntent (*page, {}, buttonsWithoutIntent);
        }
    }

    setTheme (themeBefore);
    showPage (0);
    return painted && watcher.getMistakes().isEmpty() && buttonsWithoutIntent.isEmpty();
}

void Gallery::showModalCard()
{
    closeModalCard();

    auto content = std::make_unique<juce::Label> ("Card", "What the app shows in a modal card, its settings, goes here.");
    content->setJustificationType (juce::Justification::centred);
    content->setFont (juce::Font (juce::FontOptions (ui::TextSize::body)));
    ui::setThemeColour (*content, juce::Label::backgroundColourId, &ui::Palette::background);
    content->setOpaque (true);

    // As AppShell::showModal() shows one, but with no window's title bar of Phazite's own to keep clear of.
    modal = std::make_unique<ui::ModalCard> (std::move (content),
                                             ui::ModalCard::Options { .title = "A modal card",
                                                                      .icon = ui::Icon::settings,
                                                                      .titleBarHeight = 0,
                                                                      .passKey = [] (const juce::KeyPress&) { return false; },
                                                                      .keysChanged = [] (bool) {},
                                                                      .onClose = [this] { closeModalCard(); },
                                                                      .closeWindow = [] { juce::JUCEApplicationBase::quit(); } });
    addAndMakeVisible (*modal);
    modal->open();
}

void Gallery::closeModalCard()
{
    if (modal == nullptr)
        return;

    // Called from the card's own Close, Escape or press: it goes as this returns, as the app's does.
    const auto closing = std::move (modal);
    closing->finish();
    removeChildComponent (closing.get());
}

void Gallery::paint (juce::Graphics& g)
{
    g.fillAll (ui::getPalette (*this).surface);
}

void Gallery::resized()
{
    auto area = getLocalBounds();
    auto top = area.removeFromTop (ui::Shell::titleBarHeight);
    menuBar.setBounds (top.removeFromLeft (ui::Space::xl * 3));
    scaleList.setBounds (top.removeFromRight (ui::Space::xl * 4).reduced (ui::Space::xs));
    themeList.setBounds (top.removeFromRight (ui::Space::xl * 6).reduced (ui::Space::xs));
    folderLabel.setBounds (top.reduced (ui::Space::s, 0));

    if (mistakeBar.isVisible())
    {
        const auto lines = juce::StringArray::fromLines (mistakeBar.getText()).size();
        mistakeBar.setBounds (area.removeFromBottom (lines * ui::ListRow::height + ui::Space::s));
    }

    pageList.setBounds (area.removeFromLeft (ui::Shell::leftPanelWidth));
    viewport.setBounds (area);
    layOutPage();
}

void Gallery::lookAndFeelChanged()
{
    folderLabel.setFont (juce::Font (juce::FontOptions (ui::TextSize::small)));
    mistakeBar.setFont (juce::Font (juce::FontOptions (ui::TextSize::body)));
    repaint();
}

void Gallery::setTheme (ui::ThemeName theme)
{
    look.setTheme (theme);
    themeList.setSelectedId (1 + (int) theme, juce::dontSendNotification);
    ui::refreshTheme (*getTopLevelComponent());
}

void Gallery::themeFilesChanged()
{
    // The look takes the colours read at its next setTheme().
    setTheme (look.getTheme());

    const auto mistakes = getMistakes();
    mistakeBar.setText (mistakes.joinIntoString ("\n"), juce::dontSendNotification);
    mistakeBar.setVisible (! mistakes.isEmpty());
    resized();
}

void Gallery::chooseTokensFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a folder of design tokens", watcher.getFolder());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [this] (const juce::FileChooser& chosen)
                          {
                              const auto folder = chosen.getResult();

                              if (folder.isDirectory())
                                  watchFolder (folder);
                          });
}

void Gallery::watchFolder (const juce::File& folder)
{
    // A file the gallery takes can still fail the build, whose reader is the stricter: the build is the judge.
    folderLabel.setText ("Colours from " + folder.getFullPathName()
                             + " as they are saved; build to be sure of a file. Sizes are compiled in: build again to see them change.",
                         juce::dontSendNotification);
    watcher.setFolder (folder);
}

void Gallery::layOutPage()
{
    if (page == nullptr)
        return;

    const auto width = std::max (viewport.getWidth() - viewport.getScrollBarThickness(), page->getMinimumWidth());
    page->setSize (width, page->getHeightFor (width));
}

juce::StringArray Gallery::getMenuBarNames()
{
    return { "File" };
}

juce::PopupMenu Gallery::getMenuForIndex (int, const juce::String&)
{
    juce::PopupMenu menu;
    menu.addItem (openFolderItem, "Open Tokens Folder...");
    menu.addItem (repositoryFolderItem, "Open the Repository's Tokens", watcher.getFolder() != sourceFolder);
    menu.addItem (reloadItem, "Read the Theme Files Again");
    menu.addSeparator();
    menu.addItem (quitItem, "Quit");
    return menu;
}

void Gallery::menuItemSelected (int itemID, int)
{
    switch (itemID)
    {
        case openFolderItem:
            chooseTokensFolder();
            break;
        case repositoryFolderItem:
            watchFolder (sourceFolder);
            break;
        case reloadItem:
            watcher.reload();
            break;
        case quitItem:
            juce::JUCEApplicationBase::quit();
            break;
        default:
            break;
    }
}

int Gallery::getNumRows()
{
    return (int) getPages().size();
}

void Gallery::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= getNumRows())
        return;

    const auto area = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height);
    g.setColour (ui::drawListRow (g, pageList, area, selected, false, pageList.hasKeyboardFocus (true)));
    g.setFont (juce::Font (juce::FontOptions (ui::TextSize::body)));
    g.drawText (getPages()[(size_t) row].name, area.reduced ((float) ui::Space::s, 0.0f), juce::Justification::centredLeft);
}

void Gallery::selectedRowsChanged (int lastRowSelected)
{
    if (lastRowSelected >= 0 && lastRowSelected != pageShown)
        showPage (lastRowSelected);
}
} // namespace phazite::gallery
