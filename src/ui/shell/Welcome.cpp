// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Welcome.h"
#include "Lessons.h"
#include "model/project/ExampleSongs.h"
#include "player/engine/AudioDevices.h"
#include "ui/components/Controls.h"
#include "ui/components/ValueText.h"
#include "ui/input/Keymap.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-input.h>
#include <PhaziteText/ui-shell.h>
#include <PhaziteText/units.h>

#include <juce_audio_utils/juce_audio_utils.h> // AudioDeviceSelectorComponent

#include <algorithm>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace menuWords = ::phazite::text::ui::input;
namespace units = ::phazite::text::units;
namespace buttons = ::phazite::text::ui::components::buttons;

namespace
{
    constexpr int titleHeight = controlHeight;
    constexpr int choiceDescriptionHeight = 40; // two lines
    constexpr int helpHeight = 56;              // three lines
    constexpr int testButtonWidth = 160;
    constexpr int footerButtonWidth = 96;
    constexpr int exampleButtonWidth = 140;

    struct ComingFromChoice
    {
        text::Text name;
        text::Text description;
        const char* keymap;
    };

    // clang-format off
    constexpr ComingFromChoice comingFromChoices[ComingFromPage::numChoices] {
        { words::welcome::comingFrom::flStudio::name,
          words::welcome::comingFrom::flStudio::description,
          "FL Studio" }, // not user text: the keymap's name, as the settings keep it
        { words::welcome::comingFrom::live::name,
          words::welcome::comingFrom::live::description,
          "Ableton Live" }, // not user text: the keymap's name, as the settings keep it
        { words::welcome::comingFrom::other::name,
          words::welcome::comingFrom::other::description,
          "Phazite" }, // not user text: the keymap's name, as the settings keep it
        { words::welcome::comingFrom::none::name,
          words::welcome::comingFrom::none::description,
          "Phazite" }, // not user text: the keymap's name, as the settings keep it
    };
    // clang-format on

    constexpr int comingFromGroup = 1; // the choices' radio group

    void makeTitle (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::FontOptions (TextSize::title, juce::Font::bold));
    }
} // namespace

//==============================================================================
ComingFromPage::ComingFromPage (const juce::String& keymapName, std::function<void (const juce::String&)> choose)
    : chooseKeymap (std::move (choose))
{
    setTitle (words::welcome::titles::comingFromAnotherApp);
    makeTitle (title, words::welcome::texts::comingFromAnotherMusic);
    about.setText (words::welcome::labels::phaziteCanUseThe, juce::dontSendNotification);

    for (const auto& choice : comingFromChoices)
    {
        auto* button = choices.add (new juce::ToggleButton (choice.name));
        setButtonIntent (*button, ButtonIntent::pick);
        button->setRadioGroupId (comingFromGroup);
        button->setToggleState (keymapName != Keymap::defaultName && juce::String (choice.keymap) == keymapName,
                                juce::dontSendNotification);
        // JUCE calls this for the choice a click turns off too.
        button->onClick = [this, button, keymap = juce::String (choice.keymap)]
        {
            if (button->getToggleState() && chooseKeymap != nullptr)
                chooseKeymap (keymap);
        };

        auto* description = descriptions.add (new juce::Label ({}, choice.description));
        description->setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (button);
        addAndMakeVisible (description);
    }

    addAndMakeVisible (title);
    addAndMakeVisible (about);
    lookAndFeelChanged();
}

int ComingFromPage::getChosen() const
{
    for (int i = 0; i < choices.size(); ++i)
        if (choices[i]->getToggleState())
            return i;

    return -1;
}

void ComingFromPage::lookAndFeelChanged()
{
    const auto& p = getPalette (*this);
    about.setColour (juce::Label::textColourId, p.textMuted);

    for (auto* description : descriptions)
        description->setColour (juce::Label::textColourId, p.textMuted);
}

void ComingFromPage::resized()
{
    auto area = getLocalBounds();
    title.setBounds (area.removeFromTop (titleHeight));
    about.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::m);

    for (int i = 0; i < choices.size(); ++i)
    {
        choices[i]->setBounds (area.removeFromTop (controlHeight));
        descriptions[i]->setBounds (area.removeFromTop (choiceDescriptionHeight).withTrimmedLeft (Space::xl));
        area.removeFromTop (Space::s);
    }
}

//==============================================================================
SoundPage::SoundPage (juce::AudioDeviceManager& manager, std::function<bool()> isBluetooth)
    : deviceManager (manager),
      isOutputBluetooth (std::move (isBluetooth)),
      testButton (words::welcome::controls::testSound)
{
    setTitle (words::welcome::titles::sound);
    makeTitle (title, words::welcome::texts::hearPhazite);
    about.setText (words::welcome::labels::turnYourVolumeDown, juce::dontSendNotification);
#if JUCE_WINDOWS
    help.setText (words::welcome::labels::withAnAudioInterface, juce::dontSendNotification);
#else
    help.setText (words::welcome::labels::withAnAudioInterface2, juce::dontSendNotification);
#endif

    warning.setText (
        words::welcome::labels::thisOutputIsBluetooth (units::milliseconds (units::range (bluetoothDelayLeast, bluetoothDelayMost))),
        juce::dontSendNotification);

    for (auto* label : { &about, &help, &warning })
        label->setJustificationType (juce::Justification::topLeft);

    setButtonIntent (testButton, ButtonIntent::act);
    testButton.setTooltip (words::welcome::tooltips::playsABeepThrough);
    testButton.onClick = [this] { deviceManager.playTestSound(); };

    for (auto* c : std::initializer_list<juce::Component*> { &title, &about, &testButton, &help })
        addAndMakeVisible (c);

    addChildComponent (warning);
    deviceManager.addChangeListener (this);
    changeListenerCallback (nullptr);
    lookAndFeelChanged();
}

SoundPage::~SoundPage()
{
    deviceManager.removeChangeListener (this);
}

void SoundPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    const auto bluetooth = isOutputBluetooth != nullptr && isOutputBluetooth();

    if (bluetooth != warning.isVisible())
    {
        warning.setVisible (bluetooth);
        resized();
    }
}

void SoundPage::visibilityChanged()
{
    // Made on first showing: it scans the audio devices. No inputs (the audio settings have those), outputs as stereo
    // pairs, and the sample rate and buffer size behind a button. A pair of outputs at least: given one channel, JUCE halves
    // it to no pair, and a click switched the last one off, for good. JUCE workaround W95 (docs/juce-workarounds.md).
    if (isVisible() && deviceChooser == nullptr)
    {
        deviceChooser = std::make_unique<juce::AudioDeviceSelectorComponent> (deviceManager, 0, 0, 2, 2, false, false, true, true);
        deviceChooser->setTitle (words::welcome::titles::audioOutput);
        deviceChooser->addMouseListener (this, true);
        addAndMakeVisible (*deviceChooser);
        resized();
    }
}

void SoundPage::mouseUp (const juce::MouseEvent& event)
{
    // A click on the last pair of outputs on leaves it on, and JUCE's button without its tick: the list shows each pair as it is
    // at the manager's next message. JUCE workaround W95 (docs/juce-workarounds.md).
    if (dynamic_cast<juce::ToggleButton*> (event.eventComponent) != nullptr)
        deviceManager.sendChangeMessage();
}

void SoundPage::lookAndFeelChanged()
{
    const auto& p = getPalette (*this);
    about.setColour (juce::Label::textColourId, p.textMuted);
    help.setColour (juce::Label::textColourId, p.textMuted);
    warning.setColour (juce::Label::textColourId, p.warning);
    setPrimary (testButton, true);
}

void SoundPage::resized()
{
    auto area = getLocalBounds();
    title.setBounds (area.removeFromTop (titleHeight));
    about.setBounds (area.removeFromTop (choiceDescriptionHeight));
    area.removeFromTop (Space::s);
    testButton.setBounds (
        area.removeFromTop (controlHeight).removeFromLeft (juce::jmax (testButtonWidth, testButton.getBestWidthForHeight (controlHeight))));
    area.removeFromTop (Space::m);
    help.setBounds (area.removeFromBottom (helpHeight));
    area.removeFromBottom (Space::s);

    if (warning.isVisible())
    {
        warning.setBounds (area.removeFromBottom (helpHeight));
        area.removeFromBottom (Space::s);
    }

    if (deviceChooser != nullptr)
        deviceChooser->setBounds (area);
}

//==============================================================================
SoundPackPage::SoundPackPage (SoundPacks& packs)
{
    namespace said = ::phazite::text::ui::shell::packs;
    setTitle (said::pageTitle);
    title.setText (said::pageTitle, juce::dontSendNotification);
    title.setFont (juce::FontOptions (TextSize::title, juce::Font::bold));
    about.setText (said::pageAbout, juce::dontSendNotification);
    about.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (title);
    addAndMakeVisible (about);

    for (int i = 0; i < packs.size(); ++i)
    {
        if (packs[i].getRelease().catalogued)
            continue; // the catalogue's, which its page lists

        auto* row = rows.add (new PackRow (packs[i]));
        row->onChange = [this] { resized(); };
        addAndMakeVisible (row);
    }

    setButtonIntent (more, ButtonIntent::open);
    more.setButtonText (said::moreSoundPacks);
    more.setTitle (said::moreSoundPacks);
    more.setTooltip (said::moreSoundPacksTip);
    more.onClick = [this]
    {
        if (onMoreSoundPacks != nullptr)
            onMoreSoundPacks();
    };
    addAndMakeVisible (more);

    lookAndFeelChanged();
}

void SoundPackPage::lookAndFeelChanged()
{
    about.setColour (juce::Label::textColourId, getPalette (*this).textMuted);
}

void SoundPackPage::resized()
{
    auto area = getLocalBounds();
    title.setBounds (area.removeFromTop (controlHeight));
    about.setBounds (area.removeFromTop (choiceDescriptionHeight));

    for (auto* row : rows)
    {
        area.removeFromTop (Space::m);
        row->setBounds (area.removeFromTop (row->getHeightFor (area.getWidth())));
    }

    area.removeFromTop (Space::m);
    const auto moreWidth =
        juce::roundToInt (juce::GlyphArrangement::getStringWidth (juce::FontOptions (TextSize::body), more.getButtonText())) + 2 * Space::m;
    more.setBounds (area.removeFromTop (controlHeight).removeFromLeft (moreWidth));
}

//==============================================================================
StartPage::StartPage (std::function<void (const juce::String&)> runCommand)
    : run (std::move (runCommand))
{
    setTitle (words::welcome::titles::whereToStart);
    makeTitle (title, words::welcome::texts::whereToStart);
    about.setText (
        words::welcome::labels::aNewProjectStarts (menuWords::menuPath (menuWords::menus::help, menuWords::submenus::exampleSongs),
                                                   menuWords::menuPath (menuWords::menus::help, menuWords::submenus::lessons)),
        juce::dontSendNotification);
    about.setJustificationType (juce::Justification::topLeft);
    examplesHeading.setText (menuWords::submenus::exampleSongs, juce::dontSendNotification); // what Help's submenu has
    lessonsHeading.setText (menuWords::submenus::lessons, juce::dontSendNotification);

    for (auto* heading : { &examplesHeading, &lessonsHeading })
        heading->setFont (juce::FontOptions (TextSize::body, juce::Font::bold));

    const auto addChoice = [this] (juce::OwnedArray<juce::TextButton>& buttons, const juce::String& name, const juce::String& tooltip,
                                   const juce::String& commandID)
    {
        auto* button = buttons.add (new juce::TextButton (name));
        setButtonIntent (*button, ButtonIntent::act); // an example song or a lesson, opened
        button->setTooltip (tooltip);
        button->onClick = [this, commandID]
        {
            if (run != nullptr)
                run (commandID);
        };
        addAndMakeVisible (button);
    };

    for (const auto& song : getExampleSongs())
    {
        addChoice (examples, song.name, words::welcome::openExample (std::string_view (song.name)),
                   "help.example." + juce::String (song.id)); // not user text: the command's ID
        auto* description = exampleDescriptions.add (new WrappedLabel());
        description->setText (song.description, juce::dontSendNotification);
        description->setJustificationType (juce::Justification::topLeft);
        description->setFont (juce::FontOptions (TextSize::small));
        addAndMakeVisible (description);
    }

    for (const auto& lesson : Lessons::getAll())
        addChoice (lessons, lesson.name, lesson.description, "help.lesson." + juce::String (lesson.id)); // not user text: the command's ID

    for (auto* c : std::initializer_list<juce::Component*> { &title, &about, &examplesHeading, &lessonsHeading })
        addAndMakeVisible (c);

    lookAndFeelChanged();
}

juce::Button* StartPage::findChoice (const juce::String& name) const
{
    for (auto* buttons : { &examples, &lessons })
        for (auto* button : *buttons)
            if (button->getButtonText() == name)
                return button;

    return nullptr;
}

void StartPage::lookAndFeelChanged()
{
    const auto& p = getPalette (*this);
    about.setColour (juce::Label::textColourId, p.textMuted);

    for (auto* description : exampleDescriptions)
        description->setColour (juce::Label::textColourId, p.textMuted);
}

void StartPage::resized()
{
    auto area = getLocalBounds();
    title.setBounds (area.removeFromTop (titleHeight));
    about.setBounds (area.removeFromTop (choiceDescriptionHeight));
    area.removeFromTop (Space::s);

    // Each example song a button with all of what it shows beside it, then the lessons, three to a row.
    examplesHeading.setBounds (area.removeFromTop (controlHeight));
    const auto descriptionWidth = area.getWidth() - exampleButtonWidth - Space::m;

    for (int i = 0; i < examples.size(); ++i)
    {
        auto row = area.removeFromTop (juce::jmax (controlHeight, exampleDescriptions[i]->getHeightFor (descriptionWidth)));
        examples[i]->setBounds (row.removeFromLeft (exampleButtonWidth).withHeight (controlHeight));
        exampleDescriptions[i]->setBounds (row.removeFromRight (descriptionWidth));
        area.removeFromTop (Space::xs);
    }

    area.removeFromTop (Space::s);
    lessonsHeading.setBounds (area.removeFromTop (controlHeight));
    constexpr int perRow = 3;
    const auto width = (area.getWidth() - (perRow - 1) * Space::s) / perRow;

    for (int i = 0; i < lessons.size(); ++i)
    {
        if (i % perRow == 0 && i > 0)
            area.removeFromTop (controlHeight + Space::s);

        lessons[i]->setBounds (area.getX() + (i % perRow) * (width + Space::s), area.getY(), width, controlHeight);
    }
}

//==============================================================================
WelcomePanel::WelcomePanel (SoundPacks& packs, juce::AudioDeviceManager& deviceManager, const juce::String& keymapName,
                            std::function<void (const juce::String&)> chooseKeymap, std::function<void (const juce::String&)> runCommand,
                            std::function<juce::String (const juce::String&)> nameCommand, std::function<bool()> isOutputBluetooth,
                            UsageNumbers* usageNumbers)
    : soundPack (packs.getPhaziteSounds()),
      comingFromPage (keymapName, std::move (chooseKeymap)),
      soundPage (deviceManager, std::move (isOutputBluetooth)),
      soundPackPage (packs),
      usagePage (usageNumbers != nullptr ? std::make_unique<UsagePage> (*usageNumbers) : nullptr),
      startPage (
          [this, run = std::move (runCommand)] (const juce::String& commandID)
          {
              // Once the window has gone: opening an example song can ask whether to save the open project first.
              if (run != nullptr)
                  juce::MessageManager::callAsync ([run, commandID] { run (commandID); });

              close();
          }),
      backButton (words::welcome::controls::back),
      nextButton (words::welcome::controls::next)
{
    setTitle (words::welcome::labels::welcomeToPhazite);

    heading.setText (words::welcome::labels::welcomeToPhazite, juce::dontSendNotification);
    heading.setFont (juce::FontOptions (TextSize::heading, juce::Font::bold));
    // Where this window is in the menus, by its command's name; without one, the sentence that names no place.
    const auto welcomeName = nameCommand != nullptr ? nameCommand ("help.welcome") : juce::String();
    intro.setText (welcomeName.isNotEmpty()
                       ? juce::String (words::welcome::labels::thingsToSet (menuWords::menuPath (menuWords::menus::help, welcomeName)))
                       : juce::String (words::welcome::labels::thingsToSetAlone),
                   juce::dontSendNotification);

    setButtonIntent (closeButton, ButtonIntent::act);
    closeButton.onClick = [this] { close(); };
    setButtonIntent (backButton, ButtonIntent::act);
    backButton.onClick = [this] { showPage (pages[(size_t) std::max (0, getPageIndex() - 1)].first); };
    setButtonIntent (nextButton, ButtonIntent::act);
    nextButton.onClick = [this] { showPage (pages[std::min (pages.size() - 1, (size_t) getPageIndex() + 1)].first); };

    for (auto* c : std::initializer_list<juce::Component*> { &heading, &intro, &stepLabel, &backButton, &closeButton, &nextButton })
        addAndMakeVisible (c);

    pages = { { comingFrom, &comingFromPage }, { sound, &soundPage }, { sounds, &soundPackPage } };

    if (usagePage != nullptr)
    {
        pages.emplace_back (usage, usagePage.get());
        usagePage->onAnswer = [this] { updateButtons(); };
    }

    pages.emplace_back (start, &startPage);

    for (const auto& [name, component] : pages)
        addChildComponent (component);

    soundPack.addChangeListener (this);
    lookAndFeelChanged();
    showPage (comingFrom);
}

WelcomePanel::~WelcomePanel()
{
    soundPack.removeChangeListener (this);
}

void WelcomePanel::showPage (Page newPage)
{
    page = newPage;

    for (const auto& [name, component] : pages)
        component->setVisible (name == page);

    stepLabel.setText (words::welcome::page (getPageIndex() + 1, (int) pages.size()), juce::dontSendNotification);
    updateButtons();
}

int WelcomePanel::getPageIndex() const
{
    return (int) (std::ranges::find (pages, page, [] (const auto& each) { return each.first; }) - pages.begin());
}

void WelcomePanel::updateButtons()
{
    // Not Now until the last page, where to start, which has nothing left to set up; and on Phazite Sounds' page and that
    // about the usage numbers once something has been done about them.
    const auto state = soundPack.getState();
    const auto untouched = (state == SoundPack::State::notInstalled || state == SoundPack::State::failed) && ! soundPack.isInstalled();
    const auto last = page == start;
    const auto isDone = last || (page == sounds && ! untouched) || (page == usage && usagePage->isAnswered());
    closeButton.setButtonText (isDone ? buttons::done : words::welcome::buttons::notNow);
    backButton.setVisible (page != comingFrom);
    nextButton.setVisible (! last);
    resized();
}

void WelcomePanel::lookAndFeelChanged()
{
    const auto& p = getPalette (*this);
    intro.setColour (juce::Label::textColourId, p.textMuted);
    stepLabel.setColour (juce::Label::textColourId, p.textMuted);
    setPrimary (nextButton, true);
}

void WelcomePanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void WelcomePanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);
    heading.setBounds (area.removeFromTop (32));
    intro.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::l);

    auto footer = area.removeFromBottom (controlHeight);
    area.removeFromBottom (Space::l);
    const auto buttonWidth = [] (juce::TextButton& button)
    { return juce::jmax (footerButtonWidth, button.getBestWidthForHeight (controlHeight)); };

    if (nextButton.isVisible())
    {
        nextButton.setBounds (footer.removeFromRight (buttonWidth (nextButton)));
        footer.removeFromRight (Space::s);
    }

    closeButton.setBounds (footer.removeFromRight (buttonWidth (closeButton)));
    backButton.setBounds (footer.removeFromLeft (buttonWidth (backButton)));
    footer.removeFromLeft (Space::m);
    stepLabel.setBounds (footer.removeFromLeft (footerButtonWidth));

    for (const auto& [name, component] : pages)
        component->setBounds (area);
}

void WelcomePanel::close()
{
    if (onClose != nullptr)
        onClose();

    if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState (0); // which deletes it
}
} // namespace phazite::ui
