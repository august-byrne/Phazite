// SPDX-License-Identifier: AGPL-3.0-or-later
#include "UpdatePanel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;

namespace
{
    constexpr int buttonWidth = 150; // as wide as "Download and Install" needs

    using State = Updates::State;

    juce::String describeSize (juce::int64 bytes)
    {
        return juce::File::descriptionOfSizeInBytes (bytes);
    }
} // namespace

juce::String getUpdateCommandName (const Updates& updates)
{
    if (const auto found = updates.getAvailable(); found.has_value() && isUpdateWaiting (updates))
        return words::commands::help::checkForUpdates::update (std::string_view (appName), found->version);

    return words::commands::help::checkForUpdates::name;
}

bool isUpdateWaiting (const Updates& updates)
{
    const auto state = updates.getState();
    return updates.getAvailable().has_value() && (state == State::available || state == State::downloading || state == State::ready);
}

UpdatePanel::UpdatePanel (Updates& u, std::function<void()> installUpdate)
    : updates (u),
      install (std::move (installUpdate)),
      checkAtStart (words::updatePanel::controls::checkAtStart)
{
    setTitle (words::updatePanel::titles::updates);
    title.setText (words::updatePanel::labels::updates, juce::dontSendNotification);
    title.setFont (juce::FontOptions (TextSize::heading, juce::Font::bold));
    running.setText (words::updatePanel::running (std::string_view (appName), updates.getRunningVersion()), juce::dontSendNotification);
    status.setJustificationType (juce::Justification::topLeft);
    status.setFont (juce::FontOptions (TextSize::body));
    privacy.setText (words::updatePanel::labels::phaziteThenAsksIts, juce::dontSendNotification);
    privacy.setJustificationType (juce::Justification::topLeft);
    privacy.setFont (juce::FontOptions (TextSize::small));

    setButtonIntent (action, ButtonIntent::act);
    action.onClick = [this] { runAction(); };
    setButtonIntent (release, ButtonIntent::open);
    release.onClick = [this]
    {
        const auto found = updates.getAvailable();
        (found.has_value() ? found->notes : updates.getSource().releasesPage).launchInDefaultBrowser();
    };

    setButtonIntent (checkAtStart, ButtonIntent::toggle);
    checkAtStart.setTooltip (words::updatePanel::tooltips::offUntilYouTurn);
    checkAtStart.onClick = [this] { updates.setChecksAtStart (checkAtStart.getToggleState()); };

    for (auto* component :
         std::initializer_list<juce::Component*> { &title, &running, &status, &progressBar, &action, &release, &checkAtStart, &privacy })
        addAndMakeVisible (component);

    lookAndFeelChanged();
    updates.addChangeListener (this);
    refresh();
    setSize (width, height);
}

UpdatePanel::~UpdatePanel()
{
    updates.removeChangeListener (this);
}

void UpdatePanel::refresh()
{
    const auto state = updates.getState();
    const auto found = updates.getAvailable();
    namespace says = words::updatePanel::status;
    namespace steps = words::updatePanel::steps;
    const std::string_view app (appName);
    const auto version = found.has_value() ? found->version : juce::String();
    const auto canInstall = found.has_value() && ! found->installer.isEmpty(); // Windows: elsewhere, the release's page
    juce::String said, step;

    switch (state)
    {
        case State::checking:
            said = juce::String (says::checking);
            step = juce::String (buttons::cancel);
            break;

        case State::upToDate:
        {
            const auto latest = updates.getLatestVersion();
            said = Updates::compareVersions (updates.getRunningVersion(), latest) > 0
                       ? juce::String (says::newer (latest))
                       : juce::String (says::latest (app, updates.getRunningVersion()));
            step = juce::String (steps::checkAgain);
            break;
        }

        case State::available:
            said = canInstall ? juce::String (says::available (app, version, steps::download))
                              : juce::String (says::availableOnPage (app, version));
            step = canInstall ? juce::String (steps::download) : juce::String();
            break;

        case State::downloading:
        {
            const auto size = found.has_value() ? found->size : (juce::int64) 0;
            said = juce::String (says::downloading (app, version, describeSize ((juce::int64) (updates.getProgress() * (double) size)),
                                                    describeSize (size)));
            step = juce::String (buttons::cancel);
            break;
        }

        case State::ready:
            said = juce::String (says::ready (app, version, steps::install));
            step = juce::String (steps::install);
            break;

        case State::failed:
            said = updates.getError();
            step = updates.canCheckSource() ? juce::String (words::shared::tryAgain) : juce::String();
            break;

        case State::idle:
        default:
            said = updates.canCheckSource() ? juce::String (says::notYet) : juce::String (says::cantCheck);
            step = updates.canCheckSource() ? juce::String (steps::checkNow) : juce::String();
            break;
    }

    status.setText (said, juce::dontSendNotification);
    setThemeColour (status, juce::Label::textColourId, state == State::failed ? &Palette::warning : &Palette::text);
    progress = state == State::downloading ? updates.getProgress() : 0.0;
    progressBar.setVisible (state == State::downloading);
    action.setButtonText (step);
    action.setVisible (step.isNotEmpty());
    action.setTooltip (state == State::ready ? juce::String (words::updatePanel::installTip) : juce::String());
    release.setButtonText (found.has_value() ? words::updatePanel::buttons::releaseNotes : words::updatePanel::buttons::allReleases);
    release.setTooltip (found.has_value() ? words::updatePanel::tooltips::opensTheReleasesPage
                                          : words::updatePanel::tooltips::opensTheListOf);
    checkAtStart.setToggleState (updates.checksAtStart(), juce::dontSendNotification);
}

void UpdatePanel::runAction()
{
    switch (updates.getState())
    {
        case State::checking:
        case State::downloading:
            updates.cancel();
            break;

        case State::available:
            updates.download();
            break;

        case State::ready:
            if (install != nullptr)
                install();

            break;

        case State::failed:
            if (updates.getAvailable().has_value())
                updates.download();
            else
                updates.check();

            break;

        case State::idle:
        case State::upToDate:
        default:
            updates.check();
            break;
    }
}

void UpdatePanel::lookAndFeelChanged()
{
    setThemeColour (running, juce::Label::textColourId, &Palette::textMuted);
    setThemeColour (privacy, juce::Label::textColourId, &Palette::textMuted);
    refresh();
}

void UpdatePanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void UpdatePanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);
    title.setBounds (area.removeFromTop (controlHeight));
    running.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::s);

    // The switch and what it sends, along the bottom; the buttons over them.
    privacy.setBounds (area.removeFromBottom (controlHeight * 2));
    checkAtStart.setBounds (area.removeFromBottom (controlHeight));
    area.removeFromBottom (Space::m);
    auto buttons = area.removeFromBottom (controlHeight);
    action.setBounds (buttons.removeFromLeft (buttonWidth));
    buttons.removeFromLeft (Space::s);
    release.setBounds (buttons.removeFromLeft (buttonWidth));
    area.removeFromBottom (Space::s);
    progressBar.setBounds (area.removeFromBottom (controlHeight));
    status.setBounds (area);
}
} // namespace phazite::ui
