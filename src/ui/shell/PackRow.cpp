// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PackRow.h"
#include "song/base/RealPath.h"
#include "ui/components/Controls.h"
#include "ui/components/ValueText.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <cmath>

#include <PhaziteText/services.h>
#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;

namespace
{
    constexpr int statusHeight = 36; // two lines of small text
    constexpr int buttonWidth = 120;

    namespace said = words::packs;
} // namespace

PackRow::PackRow (SoundPack& p, bool isCompact)
    : pack (p),
      compact (isCompact)
{
    const auto& release = pack.getRelease();
    setTitle (release.name);

    title.setText (release.name, juce::dontSendNotification);
    title.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
    about.setText (release.about, juce::dontSendNotification);
    about.setFont (juce::FontOptions (TextSize::small));
    status.setFont (juce::FontOptions (TextSize::small));

    for (auto* label : { &title, &about, &status })
        label->setJustificationType (juce::Justification::topLeft);

    setButtonIntent (mainButton, ButtonIntent::act);
    mainButton.onClick = [this] { mainButtonClicked(); };
    setButtonIntent (fileButton, ButtonIntent::open);
    fileButton.setButtonText (said::fromFile);
    fileButton.setTooltip (said::fromFileTip (release.zip.getFileName()));
    fileButton.onClick = [this] { chooseFile(); };
    setButtonIntent (pageButton, ButtonIntent::open);
    pageButton.setButtonText (said::openReleasePage);
    pageButton.setTooltip (said::openReleasePageTip);
    pageButton.onClick = [this] { pack.getRelease().page.launchInDefaultBrowser(); };
    setButtonIntent (showButton, ButtonIntent::open);
    showButton.setButtonText (getShowInFolderText());
    showButton.setTooltip (said::showTip);
    showButton.onClick = [this] { pack.getFolder().revealToUser(); };
    progressBar.setTitle (said::progressTitle);

    for (auto* c : std::initializer_list<juce::Component*> { &mainButton, &fileButton, &pageButton, &showButton, &progressBar, &status })
        addAndMakeVisible (c);

    if (! compact)
    {
        addAndMakeVisible (title);
        addAndMakeVisible (about);
    }

    pack.addChangeListener (this);
    update();
}

PackRow::~PackRow()
{
    pack.removeChangeListener (this);
}

void PackRow::update()
{
    using State = SoundPack::State;
    const auto& p = getPalette (*this);
    const auto& release = pack.getRelease();
    const auto state = pack.getState();
    const auto busy = state == State::downloading || state == State::installing;
    const auto record = busy ? std::nullopt : pack.getInstalled();
    const auto update = record.has_value() && pack.hasUpdate(); // another version is there: offered as a first download is
    const auto installed = record.has_value() && ! update;
    const auto size = juce::File::descriptionOfSizeInBytes (release.size);
    juce::String mainText, mainTip, statusText;
    auto statusColour = p.textMuted;

    if (installed && state == State::failed) // installed, but what came before it couldn't go to the recycle bin
    {
        statusText = pack.getError();
        statusColour = p.danger;
    }
    else if (installed)
    {
        statusText = said::installed (pack.getFolder().getFullPathName());
    }
    else if (state == State::downloading)
    {
        if (! compact)
        {
            mainText = buttons::cancel;
            mainTip = said::stopTip;
        }

        statusText = said::downloading (juce::roundToInt (pack.getProgress() * 100.0), size);
    }
    else if (state == State::installing)
    {
        if (! compact)
        {
            mainText = buttons::cancel;
            mainTip = said::stopInstallTip;
        }

        statusText = ::phazite::text::services::browser::soundPack::installing; // the services'
    }
    else
    {
        if (pack.canDownload())
        {
            mainText = state == State::failed ? juce::String (words::shared::tryAgain)
                       : update               ? juce::String (said::updateSized (size))
                       : compact              ? juce::String (said::download)
                                              : juce::String (said::downloadSized (size));
            mainTip = update ? juce::String (said::updateTip (release.version, record->version)) : juce::String (said::downloadTip (size));
        }
        else
        {
            mainText = said::openPage;
            mainTip = said::openPageTip;
        }

        if (state == State::failed)
        {
            // An update's reason alone: it may be a file of the version there held open, which isn't the download's fault.
            statusText = update               ? pack.getError()
                         : installingFromFile ? juce::String (said::failedFile (pack.getError()))
                                              : juce::String (said::failedDownload (pack.getError()));
            statusColour = p.danger;
        }
        else if (update && pack.canDownload())
        {
            statusText = said::versionInstalled (record->version, pack.getFolder().getFullPathName());
        }
        else if (pack.canDownload())
        {
            statusText = said::from (release.zip.getDomain(), pack.getFolder().getParentDirectory().getFullPathName());
        }
        else
        {
            statusText = update ? juce::String (said::cantUpdate (record->version, release.version, release.zip.getFileName()))
                                : juce::String (said::cantDownload (release.zip.getFileName()));
        }
    }

    mainButton.setButtonText (mainText);
    mainButton.setTooltip (mainTip);
    mainButton.setVisible (mainText.isNotEmpty());
    setPrimary (mainButton, ! busy);
    fileButton.setVisible (! busy && ! installed);
    pageButton.setVisible (state == State::failed && pack.canDownload()); // where it can't, Open the Download Page is it
    showButton.setVisible (installed);
    progress = state == State::installing ? -1.0 : pack.getProgress();
    progressBar.setVisible (busy);
    status.setText (statusText, juce::dontSendNotification);
    status.setColour (juce::Label::textColourId, statusColour);
    about.setColour (juce::Label::textColourId, p.textMuted);
    resized();

    if (onChange != nullptr)
        onChange();
}

void PackRow::mainButtonClicked()
{
    if (const auto state = pack.getState(); state == SoundPack::State::downloading || state == SoundPack::State::installing)
    {
        pack.cancel();
    }
    else if (pack.canDownload())
    {
        installingFromFile = false;
        pack.download();
    }
    else
    {
        pack.getRelease().page.launchInDefaultBrowser();
    }
}

void PackRow::installFromFile (const juce::File& zip)
{
    installingFromFile = true;
    pack.installFromFile (zip);
}

void PackRow::chooseFile()
{
    const auto downloads = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads");
    chooser = std::make_unique<juce::FileChooser> (said::chooseTitle (pack.getRelease().name),
                                                   downloads.isDirectory() ? downloads : juce::File(), "*.zip");

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safeThis = juce::Component::SafePointer<PackRow> (this)] (const juce::FileChooser& c)
                          {
                              if (const auto file = getRealPath (c.getResult()); safeThis != nullptr && file.existsAsFile())
                                  safeThis->installFromFile (file);
                          });
}

int PackRow::getAboutHeight (int width) const
{
    // As the label lays it out: within its border, wrapped at its width.
    const auto border = about.getBorderSize();
    juce::AttributedString text;
    text.append (about.getText(), about.getFont());
    juce::TextLayout layout;
    layout.createLayout (text, (float) (width - border.getLeftAndRight()));
    return (int) std::ceil (layout.getHeight()) + border.getTopAndBottom();
}

int PackRow::getHeightFor (int width) const
{
    auto height = controlHeight + Space::s + statusHeight;

    if (! compact)
        height += controlHeight + getAboutHeight (width) + Space::s;

    if (progressBar.isVisible())
        height += controlHeight + Space::s;

    return height;
}

void PackRow::resized()
{
    auto area = getLocalBounds();

    if (! compact)
    {
        title.setBounds (area.removeFromTop (controlHeight));
        about.setBounds (area.removeFromTop (getAboutHeight (area.getWidth())));
        area.removeFromTop (Space::s);
    }

    auto buttons = area.removeFromTop (controlHeight);

    for (auto* button : { &mainButton, &fileButton, &pageButton, &showButton })
    {
        if (button->isVisible())
        {
            button->setBounds (buttons.removeFromLeft (juce::jmax (buttonWidth, button->getBestWidthForHeight (controlHeight))));
            buttons.removeFromLeft (Space::s);
        }
    }

    area.removeFromTop (Space::s);

    if (progressBar.isVisible())
    {
        progressBar.setBounds (area.removeFromTop (controlHeight));
        area.removeFromTop (Space::s);
    }

    status.setBounds (area.removeFromTop (statusHeight));
}
} // namespace phazite::ui
