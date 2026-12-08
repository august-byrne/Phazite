// SPDX-License-Identifier: AGPL-3.0-or-later
// Get More Plug-ins (browser.getMore; docs/design/catalogue.md): the catalogue's free plug-ins (services/Catalogue.h), in the
// main window's modal card, by category (instruments, effects, tools), with a field that filters them by name, maker and
// what they do. Each row says what the plug-in is, who makes it, its licence (a link to its text), the size of its download
// and what to know of it, and has one button whose word is the state: Install, Cancel with the share downloaded, Remove,
// Update, or Open Its Page for one Phazite doesn't install (services/CatalogueInstalls.h). Over the list, until the first
// install since Phazite started, a sentence says where the files come from and whose they are; at its foot, the folder
// they go to, which Scan for Plug-ins always looks in. Nothing here asks the network: only Install does.
#pragma once

#include "services/CatalogueInstalls.h"
#include "ui/components/Controls.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace phazite::ui
{
class CataloguePage : public juce::Component,
                      private juce::ChangeListener
{
public:
    // The installs outlive it.
    explicit CataloguePage (PluginInstalls&);
    ~CataloguePage() override;

    // What it says before the first install since Phazite started.
    static juce::String getSourcesSentence();

    // For tests: the filter, the entries shown, an entry's button and what its row says went wrong, the sentence, and the
    // list's view (whose position a button that takes the keys scrolls into sight).
    SearchField& getFilter() noexcept { return filter; }
    juce::StringArray getShownIds() const;
    juce::TextButton* findButton (const juce::String& id) const;
    juce::String getErrorShown (const juce::String& id) const;
    bool showsSourcesSentence() const { return sources.isVisible(); }
    juce::Viewport& getListView() noexcept { return listView; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    void visibilityChanged() override;

private:
    class Row;

    PluginInstalls& installs;
    SearchField filter;
    juce::Label sources, empty, footer;
    juce::Component list; // the rows and the categories' headings, in listView
    juce::Viewport listView;
    juce::OwnedArray<juce::Label> headings; // one for each category, in the order shown
    std::vector<std::unique_ptr<Row>> rows; // in the catalogue's order

    void refresh();     // each row's state, from the installs
    void applyFilter(); // which rows show
    void layOutList();
    void scrollToShow (const juce::Component&);
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

    JUCE_DECLARE_NON_COPYABLE (CataloguePage)
};
} // namespace phazite::ui
