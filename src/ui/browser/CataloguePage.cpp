// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CataloguePage.h"
#include "ui/theme/LookAndFeel.h"

#include <cmath>

namespace phazite::ui
{
namespace
{
    using Kind = CatalogueEntry::Kind;
    using Category = CatalogueEntry::Category;
    using Work = PluginInstalls::Work;

    // Every word the page shows, in one place.
    namespace words
    {
        constexpr const char* title = "Get More Plug-ins";
        constexpr const char* sources = "Phazite downloads each from its maker's release on GitHub and checks that it is exactly the "
                                        "file listed here; these are other people's programs under their own licences.";
        constexpr const char* filter = "Filter by name, maker or what it does";
        constexpr const char* filterDescription = "Shows only the plug-ins whose name, maker or description has each word typed";
        constexpr const char* noMatch = "No plug-in here matches the filter.";
        constexpr const char* install = "Install";
        constexpr const char* update = "Update";
        constexpr const char* remove = "Remove";
        constexpr const char* cancel = "Cancel";
        constexpr const char* installing = "Installing...";
        constexpr const char* removing = "Removing...";
        constexpr const char* openPage = "Open Its Page";
        constexpr const char* fromItsPage = "Installed by its maker's own installer";
        constexpr const char* notHere = "No download for this computer";
        constexpr const char* licenceTip = "Opens the text of its licence in the browser";

        juce::String heading (Category category)
        {
            switch (category)
            {
                case Category::instrument:
                    return "Instruments";
                case Category::effect:
                    return "Effects";
                case Category::tool:
                    return "Tools";
            }

            return {};
        }

        juce::String byline (const CatalogueEntry& entry)
        {
            return "by " + entry.maker + (entry.version.isNotEmpty() ? ", version " + entry.version : juce::String());
        }

        juce::String installTip (const CatalogueEntry& entry, juce::int64 size)
        {
            return "Downloads " + entry.name + " (" + juce::File::descriptionOfSizeInBytes (size)
                   + ") from its maker's release and installs it for Phazite";
        }

        juce::String updateTip (const CatalogueEntry& entry, const juce::String& installed)
        {
            return "Installs " + entry.name + " " + entry.version + " in place of " + installed;
        }

        juce::String removeTip (const CatalogueEntry& entry)
        {
            return "Sends " + entry.name + " to the recycle bin";
        }

        juce::String cancelTip (const CatalogueEntry& entry)
        {
            return "Stops downloading " + entry.name;
        }

        juce::String licenceTitle (const CatalogueEntry& entry)
        {
            return "Licence of " + entry.name + ": " + entry.licence;
        }

        juce::String pageTip (const CatalogueEntry& entry)
        {
            return "Opens " + entry.name + "'s page in the browser";
        }

        juce::String cancelShare (double progress)
        {
            return juce::String (cancel) + " (" + juce::String (juce::roundToInt (progress * 100.0)) + "%)";
        }

        juce::String footer (const juce::File& folder, int leftOut)
        {
            auto text = "Installed in " + folder.getFullPathName() + ", which Scan for Plug-ins always looks in.";

            if (leftOut > 0)
                text << " " << leftOut << (leftOut == 1 ? " entry" : " entries") << " of the catalogue couldn't be read and "
                     << (leftOut == 1 ? "isn't" : "aren't") << " listed.";

            return text;
        }
    } // namespace words

    constexpr int buttonWidth = 150; // as wide as "Cancel (100%)" and "Open Its Page" need
    constexpr Category categories[] = { Category::instrument, Category::effect, Category::tool };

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

    // Whether an entry has each word of a filter in its name, maker or what it does.
    bool matches (const CatalogueEntry& entry, const juce::String& filter)
    {
        const auto text = entry.name + " " + entry.maker + " " + entry.what;

        for (const auto& word : juce::StringArray::fromTokens (filter, true))
            if (! text.containsIgnoreCase (word))
                return false;

        return true;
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
        details.setText (entry.kind == Kind::link ? words::fromItsPage
                         : archive != nullptr     ? juce::File::descriptionOfSizeInBytes (archive->size)
                                                  : words::notHere,
                         juce::dontSendNotification);

        licence.setButtonText (entry.licence);
        licence.setTitle (words::licenceTitle (entry));
        licence.setTooltip (words::licenceTip);
        licence.onClick = [this] { entry.licenceUrl.launchInDefaultBrowser(); };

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
            word = work == Work::removing ? words::removing : words::installing;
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
        action.setTitle (word + " " + entry.name);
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
const char* CataloguePage::getSourcesSentence()
{
    return words::sources;
}

CataloguePage::CataloguePage (PluginInstalls& i)
    : installs (i)
{
    setTitle (words::title);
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

    setUpLabel (sources, getBodyFont());
    sources.setText (words::sources, juce::dontSendNotification);
    addAndMakeVisible (sources);

    setUpLabel (empty, getBodyFont());
    empty.setText (words::noMatch, juce::dontSendNotification);
    list.addChildComponent (empty);

    setUpLabel (footer, getSmallFont());
    footer.setText (words::footer (installs.getFolder(), installs.getCatalogue().leftOut), juce::dontSendNotification);
    addAndMakeVisible (footer);

    for (const auto category : categories)
    {
        auto* heading = headings.add (new juce::Label());
        setUpLabel (*heading, juce::FontOptions (TextSize::title, juce::Font::bold));
        heading->setText (words::heading (category), juce::dontSendNotification);
        list.addAndMakeVisible (heading);

        for (const auto& entry : installs.getCatalogue().entries)
        {
            if (entry.category != category)
                continue;

            rows.push_back (std::make_unique<Row> (*this, entry));
            list.addAndMakeVisible (*rows.back());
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

juce::StringArray CataloguePage::getShownIds() const
{
    juce::StringArray ids;

    for (const auto& row : rows)
        if (row->isVisible())
            ids.add (row->getEntry().id);

    return ids;
}

juce::TextButton* CataloguePage::findButton (const juce::String& id) const
{
    for (const auto& row : rows)
        if (row->getEntry().id == id)
            return &row->getButton();

    return nullptr;
}

juce::String CataloguePage::getErrorShown (const juce::String& id) const
{
    for (const auto& row : rows)
        if (row->getEntry().id == id)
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
        row->setVisible (matches (row->getEntry(), text));

    layOutList();
    listView.setViewPosition (0, 0);
}

void CataloguePage::layOutList()
{
    const auto width = listView.getMaximumVisibleWidth();
    auto y = 0;
    auto anyShown = false;

    for (int c = 0; c < (int) std::size (categories); ++c)
    {
        auto* heading = headings[c];
        auto shown = false;

        for (auto& row : rows)
            shown = shown || (row->isVisible() && row->getEntry().category == categories[c]);

        heading->setVisible (shown);

        if (! shown)
            continue;

        y += anyShown ? Space::l : 0;
        heading->setBounds (Space::s, y, width - 2 * Space::s, controlHeight);
        y += controlHeight;
        anyShown = true;

        for (auto& row : rows)
        {
            if (! row->isVisible() || row->getEntry().category != categories[c])
                continue;

            const auto height = row->getHeightFor (width);
            row->setBounds (0, y, width, height);
            y += height;
        }
    }

    empty.setVisible (! anyShown);
    empty.setBounds (Space::s, 0, width - 2 * Space::s, controlHeight);
    list.setSize (width, juce::jmax (y, controlHeight));
}

void CataloguePage::scrollToShow (const juce::Component& row)
{
    const auto shown = listView.getViewArea();
    const auto bounds = row.getBounds();

    if (bounds.getY() < shown.getY())
        listView.setViewPosition (0, bounds.getY());
    else if (bounds.getBottom() > shown.getBottom())
        listView.setViewPosition (0, juce::jmin (bounds.getY(), bounds.getBottom() - shown.getHeight()));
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

    for (auto* heading : headings)
        setThemeColour (*heading, juce::Label::textColourId, &Palette::heading);
}
} // namespace phazite::ui
