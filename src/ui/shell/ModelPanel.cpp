// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ModelPanel.h"
#include "ui/components/Controls.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/services.h>
#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-shell.h>

#include <initializer_list>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;

namespace
{
    constexpr int buttonWidth = 150; // as wide as "Accept the License" needs

    using State = StoredModel::State;

    juce::String describeSize (const StoredModel& model)
    {
        return juce::File::descriptionOfSizeInBytes (model.getInfo().size);
    }
} // namespace

juce::String describeModelState (const StoredModel& model)
{
    namespace says = words::modelPanel::states;

    switch (model.getState())
    {
        case State::downloading:
            return says::downloading (juce::roundToInt (model.getProgress() * 100.0), describeSize (model));
        case State::installed:
            return says::installed (model.getFolder().getFullPathName());
        case State::failed:
            return model.getError();
        case State::notInstalled:
            break;
    }

    return says::notInstalled;
}

ModelPanel::ModelPanel (StoredModel& m)
    : model (m)
{
    const auto& info = model.getInfo();
    setTitle (words::modelPanel::title (info.name));

    name.setText (info.name, juce::dontSendNotification);
    name.setFont (juce::FontOptions (TextSize::heading, juce::Font::bold));
    about.setText (info.about, juce::dontSendNotification);
    facts.setText (words::modelPanel::facts (describeSize (model), info.licence), juce::dontSendNotification);
    trainingData.setText (info.trainingData, juce::dontSendNotification);

    for (auto* label : { &facts, &trainingData, &status })
        label->setFont (juce::FontOptions (TextSize::small));

    // The licence, then the notice it asks to go with it.
    licenceText.setTitle (words::modelPanel::licenceTitle);
    licenceText.setReadOnly (true);
    licenceText.setMultiLine (true, true);
    licenceText.setScrollbarsShown (true);
    licenceText.setCaretVisible (false);
    licenceText.setFont (juce::FontOptions (TextSize::small));
    licenceText.setText (info.notice.isEmpty() ? info.licenceText : info.notice + "\n\n" + info.licenceText, false);
    licenceText.moveCaretToTop (false);

    setButtonIntent (action, ButtonIntent::act);
    action.onClick = [this] { runAction(); };
    setButtonIntent (page, ButtonIntent::open);
    page.setButtonText (words::modelPanel::page);
    page.setTooltip (words::modelPanel::pageTip (info.page.toString (false)));
    page.onClick = [this] { model.getInfo().page.launchInDefaultBrowser(); };
    progressBar.setTitle (words::packs::progressTitle);

    for (auto* component : std::initializer_list<juce::Component*> { &name, &about, &facts, &trainingData, &licenceText, &status,
                                                                     &progressBar, &action, &page })
        addAndMakeVisible (component);

    lookAndFeelChanged();
    model.addChangeListener (this);
    setSize (width, height);
}

ModelPanel::~ModelPanel()
{
    model.removeChangeListener (this);
}

void ModelPanel::refresh()
{
    const auto state = model.getState();
    const auto accepts = model.needsAccepting();
    const auto downloads = state == State::downloading;
    juce::String step, said = describeModelState (model);

    if (downloads)
        step = juce::String (buttons::cancel);
    else if (state != State::installed && model.canDownload())
        step = accepts                  ? juce::String (words::modelPanel::accept)
               : state == State::failed ? juce::String (words::shared::tryAgain)
                                        : juce::String (words::packs::download);

    if (state == State::notInstalled && ! model.canDownload())
        said = juce::String (::phazite::text::services::models::cantDownload);
    else if (state == State::notInstalled && accepts)
        said = juce::String (words::modelPanel::mustAccept (words::modelPanel::accept));

    status.setText (said, juce::dontSendNotification);
    setThemeColour (status, juce::Label::textColourId, state == State::failed ? &Palette::warning : &Palette::text);
    progress = model.getProgress();
    progressBar.setVisible (downloads);
    action.setButtonText (step);
    action.setVisible (step.isNotEmpty());
    setPrimary (action, ! downloads);
    resized(); // what it says now may take more lines
}

void ModelPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    refresh();

    if (model.isInstalled())
        if (const auto goOn = std::exchange (onInstalled, nullptr))
            goOn(); // last: it may close the window
}

void ModelPanel::runAction()
{
    if (model.getState() == State::downloading)
        model.cancel();
    else if (model.needsAccepting())
        model.accept();
    else
        model.download();
}

void ModelPanel::lookAndFeelChanged()
{
    setThemeColour (facts, juce::Label::textColourId, &Palette::textMuted);
    setThemeColour (trainingData, juce::Label::textColourId, &Palette::textMuted);
    refresh();
}

void ModelPanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void ModelPanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);
    name.setBounds (area.removeFromTop (controlHeight));

    for (auto* label : { &about, &facts, &trainingData })
    {
        label->setBounds (area.removeFromTop (label->getHeightFor (area.getWidth())));
        area.removeFromTop (Space::s);
    }

    // The buttons along the bottom; over them how the model stands, with room under it for the progress bar; the licence in all
    // that is left.
    auto row = area.removeFromBottom (controlHeight);
    page.setBounds (row.removeFromRight (buttonWidth));
    action.setBounds (row.removeFromLeft (buttonWidth));
    area.removeFromBottom (Space::s);
    const auto said = status.getHeightFor (area.getWidth());
    auto standing = area.removeFromBottom (juce::jmax (said, controlHeight * 2));
    status.setBounds (standing.removeFromTop (said));
    progressBar.setBounds (standing.removeFromBottom (controlHeight));
    area.removeFromBottom (Space::s);
    licenceText.setBounds (area);
}
} // namespace phazite::ui
