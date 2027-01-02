// SPDX-License-Identifier: AGPL-3.0-or-later
// Get More Plug-ins and Sound Packs (browser.getMore; docs/design/catalogue.md): the catalogue's free plug-ins
// (services/Catalogue.h) and the sound packs (services/SoundPack.h: the two Phazite pins itself, then the catalogue's),
// in the main window's modal card, by category (instruments, effects, tools, then the sound packs: those of sounds and
// loops, and those of instruments), with a field that filters them by name, maker and what they do, and buttons over
// the list that show all of them, one category of plug-ins, or the sound packs. Each row says what it is, who makes it,
// its licence (a link to its text), the size of its download and what to know of it, and has one button whose word is
// the state: Install, Cancel with the share downloaded, Remove, Update, or Open Its Page for a plug-in Phazite doesn't
// install (services/CatalogueInstalls.h); a pack whose install failed shows Open Its Page and Install from a File...
// beside it. Over the list, until the first install since Phazite started, a sentence says where the files come from
// and whose they are; at its foot, the folders they go to. Nothing here asks the network: only Install does.
#pragma once

#include "services/CatalogueInstalls.h"
#include "services/SoundPack.h"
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
    // The installs and the packs outlive it; without packs, it lists the plug-ins alone. scanName: the name of the command
    // that scans for plug-ins (options.scanPlugins), which its foot names.
    CataloguePage (PluginInstalls&, SoundPacks*, const juce::String& scanName);
    ~CataloguePage() override;

    // What the list shows, as the buttons over it choose.
    enum class Show
    {
        all,
        instruments,
        effects,
        tools,
        soundPacks
    };

    void setShown (Show);
    Show getShown() const noexcept { return shown; }

    // What it says before the first install since Phazite started.
    static juce::String getSourcesSentence();

    // For tests: the filter, the buttons that choose what shows, the entries shown (a pack by its release's id), an entry's
    // button and what its row says went wrong, a pack's Install from a File..., the sentence, the foot's words, and the
    // list's view (whose position a button that takes the keys scrolls into sight).
    SearchField& getFilter() noexcept { return filter; }
    juce::TextButton* getShowButton (Show) const;
    juce::StringArray getShownIds() const;
    juce::TextButton* findButton (const juce::String& id) const;
    juce::TextButton* findFileButton (const juce::String& id) const;
    juce::String getErrorShown (const juce::String& id) const;
    bool showsSourcesSentence() const { return sources.isVisible(); }
    juce::String getFooterText() const { return footer.getText(); }
    juce::Viewport& getListView() noexcept { return listView; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    void visibilityChanged() override;

private:
    class Row;
    class PackRow;

    PluginInstalls& installs;
    const juce::String scanName;
    SoundPacks* const packs;
    Show shown = Show::all;
    SearchField filter;
    juce::OwnedArray<juce::TextButton> showButtons; // in Show's order
    juce::Label sources, empty, footer;
    juce::Component list; // the rows and the headings, in listView
    juce::Viewport listView;
    juce::OwnedArray<juce::Label> headings;         // one for each category of plug-ins, in the order shown
    juce::OwnedArray<juce::Label> packHeadings;     // the sound packs' two: of sounds and loops, then of instruments
    std::vector<std::unique_ptr<Row>> rows;         // in the catalogue's order
    std::vector<std::unique_ptr<PackRow>> packRows; // under their headings, each heading's in the packs' order

    void refresh();     // each row's state, from the installs
    void applyFilter(); // which rows show
    void layOutList();
    void scrollToShow (const juce::Component&);
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

    JUCE_DECLARE_NON_COPYABLE (CataloguePage)
};
} // namespace phazite::ui
