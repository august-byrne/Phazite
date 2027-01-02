// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CataloguePage.h"
#include "song/base/RealPath.h"
#include "text/Text.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <cmath>

#include <PhaziteText/services.h>
#include <PhaziteText/ui-browser.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace said = ::phazite::text::ui::browser::cataloguePage;

namespace
{
    using Kind = CatalogueEntry::Kind;
    using Category = CatalogueEntry::Category;
    using Work = PluginInstalls::Work;

    // Every word the page shows, in one place.
    namespace words
    {
        constexpr text::Text title = said::title;
        constexpr text::Text sources = said::sources;
        constexpr text::Text filter = said::filter;
        constexpr text::Text filterDescription = said::filterDescription;
        constexpr text::Text noMatch = said::noMatch;
        constexpr text::Text install = said::install;
        constexpr text::Text update = said::update;
        constexpr text::Text remove = said::remove;
        constexpr text::Text installing = ::phazite::text::services::browser::soundPack::installing; // the services'
        constexpr text::Text removing = said::removing;
        constexpr text::Text openPage = said::openPage;
        constexpr text::Text fromItsPage = said::fromItsPage;
        constexpr text::Text notHere = said::notHere;
        constexpr text::Text licenceTip = said::licenceTip;

        juce::String heading (Category category)
        {
            switch (category)
            {
                case Category::instrument:
                    return said::headings::instruments;
                case Category::effect:
                    return said::headings::effects;
                case Category::tool:
                    return said::headings::tools;
            }

            return {};
        }

        juce::String byline (const CatalogueEntry& entry)
        {
            return entry.version.isNotEmpty() ? juce::String (said::entries::bylineWithVersion (entry.maker, entry.version))
                                              : juce::String (said::entries::byline (entry.maker));
        }

        juce::String installTip (const CatalogueEntry& entry, juce::int64 size)
        {
            return said::entries::installTip (entry.name, juce::File::descriptionOfSizeInBytes (size));
        }

        juce::String updateTip (const CatalogueEntry& entry, const juce::String& installed)
        {
            return said::entries::updateTip (entry.name, entry.version, installed);
        }

        juce::String removeTip (const CatalogueEntry& entry)
        {
            return said::entries::removeTip (entry.name);
        }

        juce::String cancelTip (const CatalogueEntry& entry)
        {
            return said::entries::cancelTip (entry.name);
        }

        juce::String licenceTitle (const CatalogueEntry& entry)
        {
            return said::entries::licenceTitle (entry.name, entry.licence);
        }

        juce::String pageTip (const CatalogueEntry& entry)
        {
            return said::entries::pageTip (entry.name);
        }

        juce::String cancelShare (double progress)
        {
            return said::entries::cancelShare (::phazite::text::units::percent (juce::roundToInt (progress * 100.0)));
        }

        juce::String footer (const juce::File& folder, const juce::String& scan, int leftOut)
        {
            return leftOut > 0 ? juce::String (said::footerWithLeftOut (leftOut, folder.getFullPathName(), scan))
                               : juce::String (said::footer (folder.getFullPathName(), scan));
        }
    } // namespace words

    constexpr int buttonWidth = 150; // as wide as "Cancel (100%)", "Open Its Page" and "Install from a File..." need
    constexpr Category categories[] = { Category::instrument, Category::effect, Category::tool };
    constexpr bool packsHoldInstruments[] = { false, true }; // the sound packs' two headings, in their order

    using Show = CataloguePage::Show;

    // The buttons over the list, in their order.
    constexpr Show showChoices[] = { Show::all, Show::instruments, Show::effects, Show::tools, Show::soundPacks };

    juce::String getShowName (Show show)
    {
        switch (show)
        {
            case Show::all:
                return said::showAll;
            case Show::instruments:
                return said::headings::instruments;
            case Show::effects:
                return said::headings::effects;
            case Show::tools:
                return said::headings::tools;
            case Show::soundPacks:
                return said::headings::soundPacks;
        }

        return {};
    }

    // Whether a plug-in of a category shows.
    bool showsCategory (Show show, Category category)
    {
        switch (show)
        {
            case Show::all:
                return true;
            case Show::instruments:
                return category == Category::instrument;
            case Show::effects:
                return category == Category::effect;
            case Show::tools:
                return category == Category::tool;
            case Show::soundPacks:
                break;
        }

        return false;
    }

    bool showsPacks (Show show)
    {
        return show == Show::all || show == Show::soundPacks;
    }

    // A licence's short name as the list writes it.
    juce::String describeLicence (const juce::String& spdx)
    {
        return spdx == "CC0-1.0" ? juce::String (said::packs::cc0) : spdx;
    }

    // How tall a text is, wrapped to a width, in a font.
    int measureHeight (const juce::String& text, const juce::Font& font, int width)
    {
        if (text.isEmpty() || width <= 0)
            return 0;

        juce::AttributedString attributed;
        attributed.append (text, font);
        attributed.setWordWrap (juce::AttributedString::byWord);
        juce::TextLayout layout;
        layout.createLayout (attributed, (float) width);
        return (int) std::ceil (layout.getHeight());
    }

    juce::Font getBodyFont()
    {
        return juce::FontOptions (TextSize::body);
    }
    juce::Font getSmallFont()
    {
        return juce::FontOptions (TextSize::small);
    }

    void setUpLabel (juce::Label& label, const juce::Font& font)
    {
        label.setFont (font);
        label.setBorderSize ({});
        label.setJustificationType (juce::Justification::topLeft);
        label.setMinimumHorizontalScale (1.0f);
        label.setInterceptsMouseClicks (false, false);
    }

    // Whether a text has each word of a filter.
    bool matches (const juce::String& text, const juce::String& filter)
    {
        for (const auto& word : juce::StringArray::fromTokens (filter, true))
            if (! text.containsIgnoreCase (word))
                return false;

        return true;
    }

    // Whether an entry has each word of a filter in its name, maker or what it does; a pack, in its name, maker or what it is.
    bool matches (const CatalogueEntry& entry, const juce::String& filter)
    {
        return matches (entry.name + " " + entry.maker + " " + entry.what, filter);
    }

    bool matches (const SoundPack::Release& release, const juce::String& filter)
    {
        return matches (release.name + " " + release.maker + " " + release.about, filter);
    }
} // namespace

//==============================================================================
// One entry: its name, who makes it and its version, what it is, its licence, its download's size, what to know of it and
// what went wrong, and its button.
class CataloguePage::Row : public juce::Component
{
public:
    Row (CataloguePage& p, const CatalogueEntry& e)
        : page (p),
          entry (e)
    {
        setTitle (entry.name);
        setDescription (entry.what);
        setUpLabel (name, juce::FontOptions (TextSize::body, juce::Font::bold));
        setUpLabel (byline, getSmallFont());
        setUpLabel (what, getBodyFont());
        setUpLabel (details, getSmallFont());
        setUpLabel (note, getSmallFont());
        setUpLabel (error, getSmallFont());
        name.setText (entry.name, juce::dontSendNotification);
        byline.setText (words::byline (entry), juce::dontSendNotification);
        what.setText (entry.what, juce::dontSendNotification);
        note.setText (entry.note, juce::dontSendNotification);

        const auto* archive = entry.findArchive (page.installs.getPlatform());
        details.setText (entry.kind == Kind::link ? juce::String (words::fromItsPage)
                         : archive != nullptr     ? juce::File::descriptionOfSizeInBytes (archive->size)
                                                  : juce::String (words::notHere),
                         juce::dontSendNotification);

        setButtonIntent (licence, ButtonIntent::open);
        licence.setButtonText (entry.licence);
        licence.setTitle (words::licenceTitle (entry));
        licence.setTooltip (words::licenceTip);
        licence.onClick = [this] { entry.licenceUrl.launchInDefaultBrowser(); };

        setButtonIntent (action, ButtonIntent::act);
        action.setTitle (entry.name);
        action.onClick = [this] { act(); };

        for (auto* child : std::initializer_list<juce::Component*> { &name, &byline, &what, &licence, &details, &note, &error, &action })
            addAndMakeVisible (child);

        lookAndFeelChanged();
    }

    const CatalogueEntry& getEntry() const noexcept { return entry; }
    juce::TextButton& getButton() noexcept { return action; }
    juce::String getError() const { return error.isVisible() ? error.getText() : juce::String(); }

    // Its button's word and whether it can be pressed, and what went wrong with it, as the installs are now.
    void refresh()
    {
        auto& plugins = page.installs;
        const auto work = plugins.getWork();
        const auto busy = work != Work::none;
        const auto mine = busy && plugins.getWorkId() == entry.id;
        const auto installed = plugins.findInstalled (entry.id);
        const auto* archive = entry.findArchive (plugins.getPlatform());
        juce::String word, tip;
        auto enabled = true;

        if (! plugins.canInstall (entry))
        {
            word = words::openPage;
            tip = words::pageTip (entry);
        }
        else if (mine && work == Work::downloading)
        {
            word = words::cancelShare (plugins.getProgress());
            tip = words::cancelTip (entry);
        }
        else if (mine)
        {
            word = work == Work::removing ? juce::String (words::removing) : juce::String (words::installing);
            enabled = false;
        }
        else if (installed.has_value() && (installed->version != entry.version || installed->sha256 != archive->sha256))
        {
            word = words::update;
            tip = words::updateTip (entry, installed->version);
            enabled = ! busy;
        }
        else if (installed.has_value())
        {
            word = words::remove;
            tip = words::removeTip (entry);
            enabled = ! busy;
        }
        else
        {
            word = words::install;
            tip = words::installTip (entry, archive->size);
            enabled = ! busy;
        }

        action.setButtonText (word);
        action.setTitle (said::entries::actionTitle (word, entry.name));
        action.setTooltip (tip);
        action.setEnabled (enabled);

        const auto failed = plugins.getErrorId() == entry.id ? plugins.getError() : juce::String();
        error.setText (failed, juce::dontSendNotification);
        error.setVisible (failed.isNotEmpty());
    }

    // How tall it is at a width.
    int getHeightFor (int width) const
    {
        const auto textWidth = getTextWidth (width);
        auto height = Space::s + controlHeight + measureHeight (what.getText(), getBodyFont(), textWidth) + controlHeight;

        for (const auto* label : { &note, &error })
            if (label->getText().isNotEmpty() && (label != &error || error.isVisible()))
                height += Space::xs + measureHeight (label->getText(), getSmallFont(), textWidth);

        return height + Space::s;
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (Space::s);
        action.setBounds (area.removeFromRight (buttonWidth).removeFromTop (controlHeight));
        area.removeFromRight (Space::m);
        const auto textWidth = area.getWidth();

        auto top = area.removeFromTop (controlHeight);
        const auto nameWidth =
            juce::jmin (textWidth / 2, juce::roundToInt (juce::GlyphArrangement::getStringWidth (name.getFont(), entry.name)) + Space::s);
        name.setBounds (top.removeFromLeft (nameWidth).withSizeKeepingCentre (nameWidth, (int) std::ceil (name.getFont().getHeight())));
        byline.setBounds (top.withSizeKeepingCentre (top.getWidth(), (int) std::ceil (byline.getFont().getHeight())));

        what.setBounds (area.removeFromTop (measureHeight (what.getText(), getBodyFont(), textWidth)));

        auto line = area.removeFromTop (controlHeight);
        const auto licenceWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (getSmallFont(), entry.licence)) + 2 * Space::s;
        licence.setBounds (line.removeFromLeft (licenceWidth).reduced (0, Space::xs));
        line.removeFromLeft (Space::s);
        details.setBounds (line.withSizeKeepingCentre (line.getWidth(), (int) std::ceil (details.getFont().getHeight())));

        for (auto* label : { &note, &error })
        {
            if (label->getText().isEmpty() || ! label->isVisible())
                continue;

            area.removeFromTop (Space::xs);
            label->setBounds (area.removeFromTop (measureHeight (label->getText(), getSmallFont(), textWidth)));
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (getPalette (*this).border);
        g.fillRect (getLocalBounds().removeFromBottom (1));
    }

    void lookAndFeelChanged() override
    {
        setThemeColour (byline, juce::Label::textColourId, &Palette::textMuted);
        setThemeColour (details, juce::Label::textColourId, &Palette::textMuted);
        setThemeColour (note, juce::Label::textColourId, &Palette::text);
        setThemeColour (error, juce::Label::textColourId, &Palette::warning);
    }

    // A control of it that takes the keys shows it whole.
    void focusOfChildComponentChanged (FocusChangeType) override
    {
        if (hasKeyboardFocus (true))
            page.scrollToShow (*this);
    }

private:
    CataloguePage& page;
    const CatalogueEntry& entry; // the installs' catalogue's, which outlives it
    juce::Label name, byline, what, details, note, error;
    juce::TextButton licence, action;

    static int getTextWidth (int width) { return juce::jmax (0, width - 2 * Space::s - buttonWidth - Space::m); }

    void act()
    {
        auto& plugins = page.installs;

        if (! plugins.canInstall (entry))
        {
            entry.homepage.launchInDefaultBrowser();
            return;
        }

        const auto work = plugins.getWork();

        if (work == Work::downloading && plugins.getWorkId() == entry.id)
            plugins.cancel();
        else if (work != Work::none)
            return;
        else if (const auto installed = plugins.findInstalled (entry.id);
                 installed.has_value() && installed->version == entry.version
                 && installed->sha256 == entry.findArchive (plugins.getPlatform())->sha256)
            plugins.remove (entry.id);
        else
            plugins.install (entry); // an install, or an update of what is installed
    }
};

//==============================================================================
// One sound pack: its name, who made it and its version, what it is, its licence, its download's size, what to know of it,
// what went wrong, and its button: Install, Cancel with the share downloaded, Remove, or Update; or, once it failed, Open Its
// Page and Install from a File... beside it. Each pack downloads and installs on its own, beside the others.
class CataloguePage::PackRow : public juce::Component,
                               private juce::ChangeListener
{
public:
    PackRow (CataloguePage& p, SoundPack& sp)
        : page (p),
          pack (sp)
    {
        const auto& release = pack.getRelease();
        setTitle (release.name);
        setDescription (release.about);
        setUpLabel (name, juce::FontOptions (TextSize::body, juce::Font::bold));
        setUpLabel (byline, getSmallFont());
        setUpLabel (what, getBodyFont());
        setUpLabel (details, getSmallFont());
        setUpLabel (note, getSmallFont());
        setUpLabel (error, getSmallFont());
        name.setText (release.name, juce::dontSendNotification);
        byline.setText (said::entries::bylineWithVersion (release.maker, release.version), juce::dontSendNotification);
        what.setText (release.about, juce::dontSendNotification);
        note.setText (release.note, juce::dontSendNotification);
        details.setText (juce::File::descriptionOfSizeInBytes (release.size), juce::dontSendNotification);

        licence.setButtonText (describeLicence (release.licence));
        licence.setTitle (said::entries::licenceTitle (release.name, describeLicence (release.licence)));
        licence.setTooltip (said::licenceTip);
        licence.onClick = [this] { pack.getRelease().licenceUrl.launchInDefaultBrowser(); };

        action.setTitle (release.name);
        action.onClick = [this] { act(); };

        setButtonIntent (pageButton, ButtonIntent::open);
        pageButton.setButtonText (said::openPage);
        pageButton.setTitle (said::openPage);
        pageButton.setTooltip (said::packs::openPageTip (release.name));
        pageButton.onClick = [this] { pack.getRelease().page.launchInDefaultBrowser(); };

        setButtonIntent (fileButton, ButtonIntent::open);
        fileButton.setButtonText (said::packs::fromFile);
        fileButton.setTitle (said::packs::fromFile);
        fileButton.setTooltip (said::packs::fromFileTip (release.name, release.zip.getFileName()));
        fileButton.onClick = [this] { chooseFile(); };

        for (auto* child : std::initializer_list<juce::Component*> { &name, &byline, &what, &licence, &details, &note, &error, &action,
                                                                     &pageButton, &fileButton })
            addAndMakeVisible (child);

        lookAndFeelChanged();
        pack.addChangeListener (this);
        refresh();
    }

    ~PackRow() override { pack.removeChangeListener (this); }

    SoundPack& getPack() const noexcept { return pack; }
    juce::TextButton& getButton() noexcept { return action; }
    juce::TextButton& getFileButton() noexcept { return fileButton; }
    juce::String getError() const { return error.isVisible() ? error.getText() : juce::String(); }

    // Its buttons' words and whether they show, and what went wrong, as the pack is now.
    void refresh()
    {
        using State = SoundPack::State;
        const auto& release = pack.getRelease();
        const auto state = pack.getState();
        const auto size = juce::File::descriptionOfSizeInBytes (release.size);
        juce::String word, tip;
        auto enabled = true;

        if (state == State::downloading)
        {
            word = words::cancelShare (pack.getProgress());
            tip = said::packs::cancelTip (release.name);
        }
        else if (state == State::installing)
        {
            word = said::packs::cancelInstalling;
            tip = said::packs::cancelTip (release.name);
        }
        else if (state == State::removing)
        {
            word = said::removing;
            enabled = false;
        }
        else if (pack.isInstalled())
        {
            const auto update = pack.hasUpdate();
            word = update ? said::update : said::remove;
            tip = update ? juce::String (said::packs::updateTip (release.name, release.version))
                         : juce::String (said::packs::removeTip (release.name));
        }
        else if (pack.canDownload())
        {
            word = said::install;
            tip = said::packs::installTip (release.name, size);
        }
        else
        {
            word = said::openPage;
            tip = said::packs::openPageTip (release.name);
        }

        action.setButtonText (word);
        action.setTitle (said::entries::actionTitle (word, release.name));
        action.setTooltip (tip);
        action.setEnabled (enabled);

        const auto failed = state == State::failed ? pack.getError() : juce::String();
        error.setText (failed, juce::dontSendNotification);
        error.setVisible (failed.isNotEmpty());
        // Where an install or an update failed: not a Remove refused, nor an update whose version before stayed behind.
        const auto installFailed = failed.isNotEmpty() && (! pack.isInstalled() || pack.hasUpdate());
        pageButton.setVisible (installFailed && pack.canDownload());
        fileButton.setVisible (installFailed || (! pack.canDownload() && (! pack.isInstalled() || pack.hasUpdate())));
    }

    int getHeightFor (int width) const
    {
        const auto textWidth = getTextWidth (width);
        auto height = Space::s + controlHeight + measureHeight (what.getText(), getBodyFont(), textWidth) + controlHeight;

        for (const auto* label : { &note, &error })
            if (label->getText().isNotEmpty() && label->isVisible())
                height += Space::xs + measureHeight (label->getText(), getSmallFont(), textWidth);

        // The buttons beside the text, one under another, may be taller.
        auto buttons = controlHeight;

        for (const auto* button : { &pageButton, &fileButton })
            if (button->isVisible())
                buttons += Space::xs + controlHeight;

        return juce::jmax (height, Space::s + buttons) + Space::s;
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (Space::s);
        auto buttons = area.removeFromRight (buttonWidth);
        action.setBounds (buttons.removeFromTop (controlHeight));

        for (auto* button : { &pageButton, &fileButton })
        {
            if (! button->isVisible())
                continue;

            buttons.removeFromTop (Space::xs);
            button->setBounds (buttons.removeFromTop (controlHeight));
        }

        area.removeFromRight (Space::m);
        const auto textWidth = area.getWidth();

        auto top = area.removeFromTop (controlHeight);
        const auto nameWidth = juce::jmin (
            textWidth / 2, juce::roundToInt (juce::GlyphArrangement::getStringWidth (name.getFont(), name.getText())) + Space::s);
        name.setBounds (top.removeFromLeft (nameWidth).withSizeKeepingCentre (nameWidth, (int) std::ceil (name.getFont().getHeight())));
        byline.setBounds (top.withSizeKeepingCentre (top.getWidth(), (int) std::ceil (byline.getFont().getHeight())));

        what.setBounds (area.removeFromTop (measureHeight (what.getText(), getBodyFont(), textWidth)));

        auto line = area.removeFromTop (controlHeight);
        const auto licenceWidth =
            juce::roundToInt (juce::GlyphArrangement::getStringWidth (getSmallFont(), licence.getButtonText())) + 2 * Space::s;
        licence.setBounds (line.removeFromLeft (licenceWidth).reduced (0, Space::xs));
        line.removeFromLeft (Space::s);
        details.setBounds (line.withSizeKeepingCentre (line.getWidth(), (int) std::ceil (details.getFont().getHeight())));

        for (auto* label : { &note, &error })
        {
            if (label->getText().isEmpty() || ! label->isVisible())
                continue;

            area.removeFromTop (Space::xs);
            label->setBounds (area.removeFromTop (measureHeight (label->getText(), getSmallFont(), textWidth)));
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (getPalette (*this).border);
        g.fillRect (getLocalBounds().removeFromBottom (1));
    }

    void lookAndFeelChanged() override
    {
        setThemeColour (byline, juce::Label::textColourId, &Palette::textMuted);
        setThemeColour (details, juce::Label::textColourId, &Palette::textMuted);
        setThemeColour (note, juce::Label::textColourId, &Palette::text);
        setThemeColour (error, juce::Label::textColourId, &Palette::warning);
    }

    void focusOfChildComponentChanged (FocusChangeType) override
    {
        if (hasKeyboardFocus (true))
            page.scrollToShow (*this);
    }

    // As Install from a File... does with the file chosen.
    void installFromFile (const juce::File& zip) { pack.installFromFile (zip); }

private:
    CataloguePage& page;
    SoundPack& pack; // the services', which outlive it
    juce::Label name, byline, what, details, note, error;
    juce::TextButton licence, action, pageButton, fileButton;
    std::unique_ptr<juce::FileChooser> chooser;

    static int getTextWidth (int width) { return juce::jmax (0, width - 2 * Space::s - buttonWidth - Space::m); }

    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        const auto before = getHeightFor (getWidth());
        refresh();

        if (getHeightFor (getWidth()) != before)
            page.layOutList(); // an error shown or gone changes its height
        else
            resized();
    }

    void act()
    {
        using State = SoundPack::State;
        const auto state = pack.getState();

        if (state == State::downloading || state == State::installing)
            pack.cancel();
        else if (state == State::removing)
            return;
        else if (pack.isInstalled() && ! pack.hasUpdate())
            pack.remove();
        else if (pack.canDownload())
            pack.download(); // an install, or an update of what is installed
        else
            pack.getRelease().page.launchInDefaultBrowser();
    }

    void chooseFile()
    {
        const auto downloads = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads");
        chooser = std::make_unique<juce::FileChooser> (said::packs::chooseTitle (pack.getRelease().name),
                                                       downloads.isDirectory() ? downloads : juce::File(), "*.zip");

        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safeThis = juce::Component::SafePointer<PackRow> (this)] (const juce::FileChooser& c)
                              {
                                  if (const auto file = getRealPath (c.getResult()); safeThis != nullptr && file.existsAsFile())
                                      safeThis->installFromFile (file);
                              });
    }
};

//==============================================================================
juce::String CataloguePage::getSourcesSentence()
{
    return words::sources;
}

CataloguePage::CataloguePage (PluginInstalls& i, SoundPacks* sp, const juce::String& scan)
    : installs (i),
      scanName (scan),
      packs (sp)
{
    setTitle (said::title);
    setOpaque (true); // it paints the editor's background, so that a repaint here paints nothing behind it (ModalCard.h)

    filter.setTitle (words::filter);
    filter.setDescription (words::filterDescription);
    filter.setFont (getBodyFont());
    filter.onTextChange = [this] { applyFilter(); };
    filter.onEscapeKey = [this]
    {
        if (! filter.isEmpty())
            filter.clear();

        applyFilter();
    };
    addAndMakeVisible (filter);

    // What the list shows: everything, a category of plug-ins, or the sound packs; one at a time, as tabs: they show a part of
    // the list.
    for (const auto show : showChoices)
    {
        auto* button = showButtons.add (new juce::TextButton (getShowName (show)));
        button->setTitle (getShowName (show));
        button->setTooltip (said::showTip);
        button->setClickingTogglesState (true);
        button->setRadioGroupId (1);
        setButtonRole (*button, ButtonRole::tab); // it shows a part of the list
        button->onClick = [this, show] { setShown (show); };
        addAndMakeVisible (button);
    }

    showButtons.getFirst()->setToggleState (true, juce::dontSendNotification);

    setUpLabel (sources, getBodyFont());
    sources.setText (words::sources, juce::dontSendNotification);
    addAndMakeVisible (sources);

    setUpLabel (empty, getBodyFont());
    empty.setText (said::noMatch, juce::dontSendNotification);
    list.addChildComponent (empty);

    setUpLabel (footer, getSmallFont());
    auto footerText = words::footer (installs.getFolder(), scanName, installs.getCatalogue().leftOut);

    if (packs != nullptr)
        footerText << " " << said::packs::footer (packs->getFolder().getFullPathName());

    footer.setText (footerText, juce::dontSendNotification);
    addAndMakeVisible (footer);

    for (const auto category : categories)
    {
        auto* heading = headings.add (new juce::Label());
        setUpLabel (*heading, juce::FontOptions (TextSize::title, juce::Font::bold));
        heading->setText (words::heading (category), juce::dontSendNotification);
        list.addAndMakeVisible (heading);

        // The catalogue's sound packs show among the packs, below.
        for (const auto& entry : installs.getCatalogue().entries)
        {
            if (entry.category != category || entry.kind == Kind::sounds)
                continue;

            rows.push_back (std::make_unique<Row> (*this, entry));
            list.addAndMakeVisible (*rows.back());
        }
    }

    // The sound packs, Phazite's own first under each heading, as the list of them has them.
    for (const auto instruments : packsHoldInstruments)
    {
        auto* heading = packHeadings.add (new juce::Label());
        setUpLabel (*heading, juce::FontOptions (TextSize::title, juce::Font::bold));
        heading->setText (instruments ? said::headings::packsOfInstruments : said::headings::packsOfSounds, juce::dontSendNotification);
        list.addChildComponent (heading);

        for (int p = 0; packs != nullptr && p < packs->size(); ++p)
        {
            if ((*packs)[p].getRelease().holdsInstruments() != instruments)
                continue;

            packRows.push_back (std::make_unique<PackRow> (*this, (*packs)[p]));
            list.addAndMakeVisible (*packRows.back());
        }
    }

    listView.setViewedComponent (&list, false);
    listView.setScrollBarsShown (true, false);
    listView.setWantsKeyboardFocus (false); // Tab goes from the filter to the rows' buttons, each brought into sight
    addAndMakeVisible (listView);

    lookAndFeelChanged();
    installs.addChangeListener (this);
    refresh();
}

CataloguePage::~CataloguePage()
{
    installs.removeChangeListener (this);
}

void CataloguePage::setShown (Show show)
{
    shown = show;

    for (int b = 0; b < showButtons.size(); ++b)
        showButtons[b]->setToggleState (showChoices[b] == show, juce::dontSendNotification);

    applyFilter();
}

juce::TextButton* CataloguePage::getShowButton (Show show) const
{
    for (int b = 0; b < showButtons.size(); ++b)
        if (showChoices[b] == show)
            return showButtons[b];

    return nullptr;
}

juce::StringArray CataloguePage::getShownIds() const
{
    juce::StringArray ids;

    for (const auto& row : rows)
        if (row->isVisible())
            ids.add (row->getEntry().id);

    for (const auto& row : packRows)
        if (row->isVisible())
            ids.add (row->getPack().getRelease().id);

    return ids;
}

juce::TextButton* CataloguePage::findButton (const juce::String& id) const
{
    for (const auto& row : rows)
        if (row->getEntry().id == id)
            return &row->getButton();

    for (const auto& row : packRows)
        if (row->getPack().getRelease().id == id)
            return &row->getButton();

    return nullptr;
}

juce::TextButton* CataloguePage::findFileButton (const juce::String& id) const
{
    for (const auto& row : packRows)
        if (row->getPack().getRelease().id == id)
            return &row->getFileButton();

    return nullptr;
}

juce::String CataloguePage::getErrorShown (const juce::String& id) const
{
    for (const auto& row : rows)
        if (row->getEntry().id == id)
            return row->getError();

    for (const auto& row : packRows)
        if (row->getPack().getRelease().id == id)
            return row->getError();

    return {};
}

void CataloguePage::refresh()
{
    for (auto& row : rows)
        row->refresh();

    // The sentence stays over the list until the first install since Phazite started.
    if (sources.isVisible() == installs.hasInstalledThisSession())
    {
        sources.setVisible (! installs.hasInstalledThisSession());
        resized();
    }

    layOutList(); // an error shown or gone changes a row's height
}

void CataloguePage::applyFilter()
{
    const auto text = filter.getText().trim();

    for (auto& row : rows)
        row->setVisible (showsCategory (shown, row->getEntry().category) && matches (row->getEntry(), text));

    for (auto& row : packRows)
        row->setVisible (showsPacks (shown) && matches (row->getPack().getRelease(), text));

    layOutList();
    listView.setViewPosition (0, 0);
}

void CataloguePage::layOutList()
{
    const auto width = listView.getMaximumVisibleWidth();
    auto y = 0;
    auto anyShown = false;

    // A heading, then its rows that show; nothing where none does.
    const auto layOut = [&] (juce::Label& heading, auto& sectionRows, auto&& belongs)
    {
        auto any = false;

        for (auto& row : sectionRows)
            any = any || (row->isVisible() && belongs (*row));

        heading.setVisible (any);

        if (! any)
            return;

        y += anyShown ? Space::l : 0;
        heading.setBounds (Space::s, y, width - 2 * Space::s, controlHeight);
        y += controlHeight;
        anyShown = true;

        for (auto& row : sectionRows)
        {
            if (! row->isVisible() || ! belongs (*row))
                continue;

            const auto height = row->getHeightFor (width);
            row->setBounds (0, y, width, height);
            y += height;
        }
    };

    for (int c = 0; c < (int) std::size (categories); ++c)
        layOut (*headings[c], rows, [c] (const Row& row) { return row.getEntry().category == categories[c]; });

    for (int h = 0; h < (int) std::size (packsHoldInstruments); ++h)
        layOut (*packHeadings[h], packRows,
                [h] (const PackRow& row) { return row.getPack().getRelease().holdsInstruments() == packsHoldInstruments[h]; });

    empty.setVisible (! anyShown);
    empty.setBounds (Space::s, 0, width - 2 * Space::s, controlHeight);
    list.setSize (width, juce::jmax (y, controlHeight));
}

void CataloguePage::scrollToShow (const juce::Component& row)
{
    const auto shownArea = listView.getViewArea();
    const auto bounds = row.getBounds();

    if (bounds.getY() < shownArea.getY())
        listView.setViewPosition (0, bounds.getY());
    else if (bounds.getBottom() > shownArea.getBottom())
        listView.setViewPosition (0, juce::jmin (bounds.getY(), bounds.getBottom() - shownArea.getHeight()));
}

void CataloguePage::visibilityChanged()
{
    if (isShowing())
        filter.grabKeyboardFocus();
}

void CataloguePage::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).background);
}

void CataloguePage::resized()
{
    auto area = getLocalBounds().reduced (Space::l);
    filter.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::s);

    // The tabs that choose what shows, each as wide as its word needs.
    auto line = area.removeFromTop (controlHeight);

    for (auto* button : showButtons)
    {
        const auto width =
            juce::roundToInt (juce::GlyphArrangement::getStringWidth (getBodyFont(), button->getButtonText())) + 2 * Space::m;
        button->setBounds (line.removeFromLeft (width));
    }

    area.removeFromTop (Space::s);

    if (sources.isVisible())
    {
        sources.setBounds (area.removeFromTop (measureHeight (sources.getText(), getBodyFont(), area.getWidth())));
        area.removeFromTop (Space::s);
    }

    footer.setBounds (area.removeFromBottom (measureHeight (footer.getText(), getSmallFont(), area.getWidth())));
    area.removeFromBottom (Space::s);
    listView.setBounds (area);
    layOutList();
}

void CataloguePage::lookAndFeelChanged()
{
    const auto& p = getPalette (*this);
    filter.setTextToShowWhenEmpty (words::filter, p.textMuted);
    setThemeColour (sources, juce::Label::textColourId, &Palette::text);
    setThemeColour (empty, juce::Label::textColourId, &Palette::textMuted);
    setThemeColour (footer, juce::Label::textColourId, &Palette::textMuted);

    for (const auto* each : { &headings, &packHeadings })
        for (auto* heading : *each)
            setThemeColour (*heading, juce::Label::textColourId, &Palette::heading);
}
} // namespace phazite::ui
