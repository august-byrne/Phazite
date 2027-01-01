// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundGeneratorPanel.h"
#include "model/devices/SwapModel.h"
#include "model/project/ProjectContext.h"
#include "player/engine/Preview.h"
#include "services/Settings.h"
#include "text/Text.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-shell.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell::soundPanel;

using devices::drums::DrumKind;
using devices::drums::DrumRecipe;
using devices::drums::Trait;

namespace
{
    constexpr int kindWidth = 128, countWidth = 40, countLabelWidth = 52, generateWidth = 104, historyWidth = 72, holdLabelWidth = 44;
    constexpr int distanceLabelWidth = 132, distanceWidth = 160;
    constexpr int leastCardWidth = 304, waveHeight = 92, buttonHeight = 26;
    constexpr int dragThreshold = 5; // pixels the pointer moves before a press is a drag

    constexpr auto distanceStep = 10.0;
    constexpr auto distancePerPercent = devices::drums::traitMost / 100.0;

    // A row of buttons, each as wide as its text, going on to another line where one doesn't fit: how high they are together.
    template <typename Buttons>
    int layOutInLines (juce::Rectangle<int> area, const Buttons& buttons)
    {
        auto x = area.getX(), y = area.getY();

        for (const auto& button : buttons)
        {
            const auto width = button->getBestWidthForHeight (buttonHeight);

            if (x > area.getX() && x + width > area.getRight())
            {
                x = area.getX();
                y += buttonHeight + Space::xs;
            }

            button->setBounds (x, y, width, buttonHeight);
            x += width + Space::xs;
        }

        return y + buttonHeight - area.getY();
    }
} // namespace

//==============================================================================
SoundGeneratorPanel::Card::Wave::Wave (const juce::String& description, const SoundOutline& outlineToShow)
    : juce::Button (description),
      outline (outlineToShow)
{
    setTitle (description);
    setTooltip (words::tooltips::wave);
    setButtonIntent (*this, ButtonIntent::act);
}

void SoundGeneratorPanel::Card::Wave::setSelected (bool shouldBe)
{
    if (std::exchange (selected, shouldBe) != shouldBe)
        repaint();
}

void SoundGeneratorPanel::Card::Wave::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    const auto& p = getPalette (*this);
    const auto area = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (p.surfaceRaised);
    g.fillRoundedRectangle (area, cornerRadius);

    if (isHighlighted || isDown)
    {
        g.setColour (p.hover);
        g.fillRoundedRectangle (area, cornerRadius);
    }

    const auto focused = hasKeyboardFocus (true);
    g.setColour (focused ? p.focus : selected ? p.accent : p.controlBorder);
    g.drawRoundedRectangle (area, cornerRadius, focused || selected ? 2.0f : 1.0f);

    auto inside = getLocalBounds().reduced (Space::s, Space::xs);
    g.setColour (p.text);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (getButtonText(), inside.removeFromTop (juce::roundToInt (TextSize::small * 1.5f)), juce::Justification::centredLeft, true);

    const auto drawn = inside.toFloat();
    const auto step = drawn.getWidth() / (float) outline.size();
    g.setColour (selected ? p.accent : p.textMuted);

    for (std::size_t i = 0; i < outline.size(); ++i)
    {
        const auto height = std::max (1.0f, drawn.getHeight() * outline[i]);
        g.fillRect (juce::Rectangle<float> (drawn.getX() + step * (float) i, drawn.getCentreY() - height / 2.0f,
                                            std::max (1.0f, step - 1.0f), height));
    }
}

void SoundGeneratorPanel::Card::Wave::mouseDown (const juce::MouseEvent& e)
{
    draggedOut = false;
    juce::Button::mouseDown (e);
}

void SoundGeneratorPanel::Card::Wave::mouseDrag (const juce::MouseEvent& e)
{
    if (draggedOut)
        return;

    if (e.getDistanceFromDragStart() < dragThreshold || e.mods.isPopupMenu())
    {
        juce::Button::mouseDrag (e);
        return;
    }

    draggedOut = true;
    setState (buttonNormal); // no click as the button goes up

    if (onDragOut != nullptr)
        onDragOut();
}

void SoundGeneratorPanel::Card::Wave::mouseUp (const juce::MouseEvent& e)
{
    if (! std::exchange (draggedOut, false))
        juce::Button::mouseUp (e);
}

//==============================================================================
SoundGeneratorPanel::Card::Card (SoundGeneratorPanel& panel, std::size_t place, const SetSound& sound)
    : wave (describeRecipe (sound.recipe), sound.outline),
      keepButton (words::card::keep),
      lockButton (words::card::lock),
      moreButton (words::card::more),
      favoriteButton (words::card::favorite)
{
    const auto description = describeRecipe (sound.recipe);

    // Each says which sound it is for, as a screen reader reads it alone.
    const auto setUp = [this, &description] (juce::TextButton& button, ButtonIntent intent, const juce::String& tooltip)
    {
        button.setTitle (words::card::title (button.getButtonText(), description));
        button.setTooltip (tooltip);
        setButtonIntent (button, intent);
        addAndMakeVisible (button);
    };

    setUp (keepButton, ButtonIntent::act, words::tooltips::keep);
    setUp (favoriteButton, ButtonIntent::toggle, words::tooltips::favorite);
    setUp (lockButton, ButtonIntent::toggle, words::tooltips::lock);
    setUp (moreButton, ButtonIntent::act, words::tooltips::more);

    wave.onClick = [&panel, place] { panel.play (place); };
    wave.onDragOut = [&panel, place, this] { panel.startDrag (place, wave); };
    keepButton.onClick = [&panel, place] { panel.keep (place); };
    favoriteButton.onClick = [&panel, place, this] { panel.setFavorite (place, ! favoriteButton.getToggleState()); };
    lockButton.onClick = [&panel, place, this] { panel.generator.setLocked (place, ! lockButton.getToggleState()); };
    moreButton.onClick = [&panel, place] { panel.moreLike (place); };
    addAndMakeVisible (wave);
}

void SoundGeneratorPanel::Card::update (bool isSelected, bool isLocked, bool isFavorite)
{
    wave.setSelected (isSelected);
    lockButton.setToggleState (isLocked, juce::dontSendNotification);
    favoriteButton.setToggleState (isFavorite, juce::dontSendNotification);
}

void SoundGeneratorPanel::Card::resized()
{
    auto area = getLocalBounds();
    wave.setBounds (area.removeFromTop (waveHeight));
    area.removeFromTop (Space::xs);
    layOutInLines (area, std::initializer_list<juce::TextButton*> { &keepButton, &favoriteButton, &lockButton, &moreButton });
}

//==============================================================================
SoundGeneratorPanel::SoundGeneratorPanel (ProjectContext& c, SoundGenerator& made, Settings& s, Previewer& p)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 4.0),
      context (c),
      generator (made),
      settings (s),
      previewer (p),
      countField (words::titles::count, 1.0, SoundSetRequest::mostSounds, 1.0, Settings::soundsPerSet.defaultValue),
      generateButton (words::buttons::generate),
      backButton (words::buttons::back),
      forwardButton (words::buttons::forward),
      fitButton (words::buttons::fit),
      tryButton (words::buttons::tryInSong),
      distanceFader (Fader::Direction::horizontal, words::titles::distance, SoundGenerator::defaultDistance)
{
    setTitle (words::titles::soundGenerator);
    setOpaque (true);

    for (auto* label : { &countLabel, &holdLabel, &distanceLabel, &setLabel, &message })
        label->setFont (juce::FontOptions (TextSize::body));

    wordsField.setTitle (words::titles::words);
    wordsField.setTooltip (words::tooltips::words);
    wordsField.setFont (juce::FontOptions (TextSize::body));
    wordsField.setJustification (juce::Justification::centredLeft);
    wordsField.setIndents (Space::s - 2, 0); // as far in as the text of the kind's box
    wordsField.onReturnKey = [this] { generate(); };
    wordsField.onEscapeKey = [this] { escape(); };
    showPlaceholder();

    kindBox.setTitle (words::titles::kind);

    for (const auto kind : devices::drums::allDrumKinds)
        kindBox.addItem (getDrumKindName (kind), (int) kind + 1);

    kindBox.setSelectedId ((int) DrumKind::kick + 1, juce::dontSendNotification);
    kindBox.onChange = [this] { updateTarget(); };

    countLabel.setText (words::labels::sounds, juce::dontSendNotification);
    countField.setTooltip (words::tooltips::count);
    countField.textFromValueFunction = [] (double count) { return juce::String (juce::roundToInt (count)); };
    countField.valueFromTextFunction = [] (const juce::String& typed)
    { return std::round (typed.retainCharacters ("0123456789.").getDoubleValue()); };
    countField.updateText();
    countField.setValue (settings.get (Settings::soundsPerSet), juce::dontSendNotification);
    countField.onValueChange = [this] { settings.set (Settings::soundsPerSet, std::round (countField.getValue())); };

    setPrimary (generateButton, true);
    setButtonIntent (generateButton, ButtonIntent::act);
    generateButton.setTooltip (words::tooltips::generate);
    generateButton.onClick = [this] { generate(); };

    for (std::size_t i = 0; i < allSoundCharacters.size(); ++i)
    {
        auto& button = characterButtons[i];
        button = std::make_unique<juce::TextButton> (getSoundCharacterName (allSoundCharacters[i]));
        button->setClickingTogglesState (true);
        setButtonIntent (*button, ButtonIntent::toggle);
        addAndMakeVisible (*button);
    }

    holdLabel.setText (words::labels::hold, juce::dontSendNotification);

    for (std::size_t i = 0; i < holdButtons.size(); ++i)
    {
        const auto trait = devices::drums::allTraits[i];
        auto& button = holdButtons[i];
        button = std::make_unique<juce::TextButton> (getTraitName (trait));
        button->setTitle (words::titles::hold (getTraitName (trait)));
        button->setTooltip (words::tooltips::hold);
        setButtonIntent (*button, ButtonIntent::toggle);
        button->onClick = [this, trait] { holdClicked (trait); };
        addAndMakeVisible (*button);
    }

    setButtonIntent (fitButton, ButtonIntent::toggle);
    fitButton.setTooltip (words::tooltips::fit);
    fitButton.setToggleState (true, juce::dontSendNotification);

    setButtonIntent (tryButton, ButtonIntent::toggle);
    tryButton.onClick = [this]
    {
        if (! tryButton.getToggleState())
            putBack();
    };

    distanceLabel.setText (words::labels::distance, juce::dontSendNotification);
    distanceFader.setTooltip (words::tooltips::distance);
    distanceFader.setRange (0.0, devices::drums::traitMost, distanceStep);
    distanceFader.setValue (SoundGenerator::defaultDistance, juce::dontSendNotification);
    distanceFader.textFromValueFunction = [] (double value) -> juce::String
    { return ::phazite::text::units::percent (juce::roundToInt (value / distancePerPercent)); };
    distanceFader.valueFromTextFunction = [] (const juce::String& typed) { return typed.getDoubleValue() * distancePerPercent; };

    for (auto* button : { &backButton, &forwardButton })
        setButtonIntent (*button, ButtonIntent::act);

    backButton.onClick = [this] { generator.goBack(); };
    forwardButton.onClick = [this] { generator.goForward(); };
    setLabel.setJustificationType (juce::Justification::centredRight);
    message.setJustificationType (juce::Justification::centredLeft);
    message.setMinimumHorizontalScale (1.0f);

    viewport.setViewedComponent (&grid, false);
    viewport.setScrollBarsShown (true, false);

    for (auto* component : std::initializer_list<juce::Component*> { &wordsField, &kindBox, &countLabel, &countField, &generateButton,
                                                                     &holdLabel, &fitButton, &tryButton, &distanceLabel, &distanceFader,
                                                                     &message, &viewport, &backButton, &forwardButton, &setLabel })
        addAndMakeVisible (component);

    generator.addChangeListener (this);
    updateTarget();
    showSet();
}

SoundGeneratorPanel::~SoundGeneratorPanel()
{
    generator.removeChangeListener (this);
    stopPlaying();
}

juce::TextButton& SoundGeneratorPanel::getCharacterButton (SoundCharacter character)
{
    return *characterButtons[(std::size_t) character];
}

juce::TextButton& SoundGeneratorPanel::getHoldButton (Trait trait)
{
    return *holdButtons[(std::size_t) trait];
}

DrumKind SoundGeneratorPanel::getKind() const
{
    const auto index = std::clamp (kindBox.getSelectedId() - 1, 0, (int) devices::drums::allDrumKinds.size() - 1);
    return devices::drums::allDrumKinds[(std::size_t) index];
}

const DrumRecipe* SoundGeneratorPanel::findRecipe (std::size_t place) const
{
    const auto* set = generator.getSet();
    return set != nullptr && place < set->sounds.size() ? &set->sounds[place].recipe : nullptr;
}

void SoundGeneratorPanel::say (const juce::String& text)
{
    message.setText (text, juce::dontSendNotification);
    updateMessageTip();
}

void SoundGeneratorPanel::updateMessageTip()
{
    const auto text = message.getText();
    const auto room = (float) message.getBorderSize().subtractedFrom (message.getLocalBounds()).getWidth();
    message.setTooltip (juce::GlyphArrangement::getStringWidth (message.getFont(), text) > room ? text : juce::String());
}

void SoundGeneratorPanel::showPlaceholder()
{
    wordsField.setTextToShowWhenEmpty (words::placeholders::words, getPalette (*this).textMuted);
}

void SoundGeneratorPanel::lookAndFeelChanged()
{
    showPlaceholder();
}

//==============================================================================
void SoundGeneratorPanel::generate()
{
    SoundGenerator::Ask ask;
    ask.kind = getKind();
    ask.words = wordsField.getText();
    ask.fitToSong = fitButton.getToggleState();

    for (std::size_t i = 0; i < characterButtons.size(); ++i)
        if (characterButtons[i]->getToggleState())
            ask.characters.push_back (allSoundCharacters[i]);

    showsNewSet = true;

    if (const auto done = generator.generate (ask, context); done.failed())
    {
        showsNewSet = false;
        say (done.getErrorMessage());
    }
}

void SoundGeneratorPanel::moreLike (std::size_t place)
{
    showsNewSet = true;

    const auto distance = juce::roundToInt (distanceFader.getValue());

    if (const auto done = generator.generateLike (place, distance, fitButton.getToggleState(), context); done.failed())
    {
        showsNewSet = false;
        say (done.getErrorMessage());
    }
}

void SoundGeneratorPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    showSet();
}

void SoundGeneratorPanel::showSet()
{
    const auto* set = generator.getSet();
    std::vector<DrumRecipe> recipes;

    if (set != nullptr)
        for (const auto& sound : set->sounds)
            recipes.push_back (sound.recipe);

    if (recipes != shownRecipes)
    {
        shownRecipes = std::move (recipes);
        selected.reset();
        cards.clear();

        for (std::size_t place = 0; place < shownRecipes.size(); ++place)
        {
            cards.push_back (std::make_unique<Card> (*this, place, set->sounds[place]));
            grid.addAndMakeVisible (*cards.back());
        }

        layOutCards();
        viewport.setViewPosition (0, 0);

        // No card is left to keep it by.
        if (tried.has_value() && std::find (shownRecipes.begin(), shownRecipes.end(), *tried) == shownRecipes.end())
            putBack();
    }

    if (set == nullptr)
    {
        say (words::messages::nothingYet);
    }
    else if (std::exchange (showsNewSet, false))
    {
        // The kind the words named, which the next set is of unless they change.
        kindBox.setSelectedId ((int) set->kind + 1, juce::dontSendNotification);
        say (set->unusedWords.isEmpty() ? juce::String() : juce::String (words::messages::unused (text::joinList (set->unusedWords))));
        updateTarget();
    }

    updateCards();
    setLabel.setText (set != nullptr ? juce::String (words::labels::madeFrom (set->seed)) : juce::String(), juce::dontSendNotification);
    backButton.setEnabled (generator.canGoBack());
    forwardButton.setEnabled (generator.canGoForward());
    updateHolds();
}

void SoundGeneratorPanel::updateCards()
{
    const auto* set = generator.getSet();

    // A set made since, by an assistant, may be smaller: its message, still to come, makes the cards again.
    for (std::size_t place = 0; set != nullptr && place < std::min (cards.size(), set->sounds.size()); ++place)
        cards[place]->update (selected == place, set->sounds[place].locked, generator.isFavorite (place));
}

//==============================================================================
void SoundGeneratorPanel::updateHolds()
{
    const auto* recipe = selected.has_value() ? findRecipe (*selected) : nullptr;

    for (std::size_t i = 0; i < holdButtons.size(); ++i)
    {
        const auto trait = devices::drums::allTraits[i];
        const auto isHeld = generator.getHeld (trait).has_value();
        holdButtons[i]->setToggleState (isHeld, juce::dontSendNotification);
        holdButtons[i]->setEnabled (isHeld || (recipe != nullptr && devices::drums::usesTrait (recipe->kind, trait)));
    }
}

void SoundGeneratorPanel::holdClicked (Trait trait)
{
    if (generator.getHeld (trait).has_value())
        generator.setHeld (trait, std::nullopt);
    else if (const auto* recipe = selected.has_value() ? findRecipe (*selected) : nullptr)
        generator.setHeld (trait, recipe->get (trait));
}

//==============================================================================
void SoundGeneratorPanel::play (std::size_t place)
{
    const auto* recipe = findRecipe (place);

    if (recipe == nullptr)
        return;

    // Not showSet(), which may make the cards again: the click this comes from is one of theirs.
    selected = place;
    updateCards();
    updateHolds();

    if (tryButton.getToggleState() && tryInSong (place))
        return;

    playedLast.reset();

    if (previewer.playSound (devices::drums::makeSound (*recipe, generatedSoundRate), generatedSoundRate))
        playedLast = previewer.getPlayNumber();
}

bool SoundGeneratorPanel::tryInSong (std::size_t place)
{
    const auto* recipe = findRecipe (place);
    target = recipe != nullptr ? findSoundTarget (context, recipe->kind) : std::nullopt;

    // Nowhere for this one, which then plays by itself, and not over the one tried before.
    if (! target.has_value())
    {
        putBack();
        return false;
    }

    if (swap == nullptr || ! swap->isOpen() || swap->getDevice() != target->device || swap->getPad() != target->pad)
    {
        putBack();
        swap = std::make_unique<Swap> (context, target->device, target->pad, Swap::Tries::passingFiles);
    }

    const auto file = generator.getTemporaryFile (place);

    if (file.error.isNotEmpty())
    {
        putBack();
        say (file.error);
        return false;
    }

    if (! swap->isOpen() || ! swap->tryFile (file.file))
    {
        putBack();
        say (words::messages::couldntTry (target->trackName));
        return false;
    }

    stopPlaying();
    tried = *recipe;
    triedOn = target->trackName;
    say (words::messages::trying (target->trackName));
    return true;
}

void SoundGeneratorPanel::putBack()
{
    swap = nullptr; // which puts back what was there, unless it was kept

    if (tried.has_value())
        say ({}); // no longer what plays on the track

    tried.reset();
}

bool SoundGeneratorPanel::isPlaying() const
{
    return playedLast.has_value() && previewer.isPlaying() && previewer.getPlayNumber() == *playedLast;
}

void SoundGeneratorPanel::stopPlaying()
{
    if (isPlaying())
        previewer.stop();

    playedLast.reset();
}

void SoundGeneratorPanel::stop()
{
    putBack();
    stopPlaying();
}

void SoundGeneratorPanel::keep (std::size_t place)
{
    const auto* recipe = findRecipe (place);

    if (recipe == nullptr)
        return;

    // The one tried in the song now is kept there, as one undo step, which copies it into the project.
    if (swap != nullptr && swap->isOpen() && tried == *recipe)
    {
        swap->keep();
        const auto isKept = swap->wasKept();
        putBack();
        say (isKept ? juce::String (words::messages::keptOnPad (triedOn)) : juce::String (words::messages::couldntKeep (triedOn)));
        return;
    }

    const auto saved = generator.keep (place, context);
    say (saved.error.isEmpty() ? juce::String (words::messages::kept (saved.file.getFileNameWithoutExtension())) : saved.error);
}

void SoundGeneratorPanel::setFavorite (std::size_t place, bool favorite)
{
    if (const auto error = generator.setFavorite (place, favorite); error.isNotEmpty())
        say (error);
}

void SoundGeneratorPanel::startDrag (std::size_t place, juce::Component& source)
{
    const auto file = generator.getTemporaryFile (place);

    if (file.error.isNotEmpty())
    {
        say (file.error);
        return;
    }

    startDragging (makeFileDrag (file.file), &source, juce::ScaledImage(), true); // into any of Phazite's windows
}

//==============================================================================
void SoundGeneratorPanel::updateTarget()
{
    const auto* set = generator.getSet();
    target = findSoundTarget (context, set != nullptr ? set->kind : getKind());
    const auto text =
        target.has_value() ? juce::String (words::buttons::tryOn (target->trackName)) : juce::String (words::buttons::tryInSong);

    if (tryButton.getButtonText() != text)
        tryButton.setButtonText (text);

    tryButton.setTooltip (target.has_value() ? words::tooltips::tryInSong : words::tooltips::nowhereToTry);
    tryButton.setEnabled (target.has_value() || tryButton.getToggleState());
}

void SoundGeneratorPanel::tick()
{
    updateTarget();

    // Something else changed the song, which kept what was tried first.
    if (swap != nullptr && ! swap->isOpen())
        putBack();
}

void SoundGeneratorPanel::sightChanged()
{
    if (! isInSight (*this))
        stop();
}

//==============================================================================
void SoundGeneratorPanel::takeKeys()
{
    wordsField.grabKeyboardFocus();
}

bool SoundGeneratorPanel::keyPressed (const juce::KeyPress& pressed)
{
    if (pressed != juce::KeyPress::escapeKey)
        return false; // the window's, which runs the shortcuts

    escape();
    return true;
}

void SoundGeneratorPanel::escape()
{
    // What plays, or is tried in the song, goes first, as in the browser.
    if (swap != nullptr || isPlaying())
        stop();
    else if (onClose != nullptr)
        onClose();
}

//==============================================================================
void SoundGeneratorPanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void SoundGeneratorPanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);

    auto ask = area.removeFromTop (controlHeight);
    generateButton.setBounds (ask.removeFromRight (generateWidth));
    ask.removeFromRight (Space::s);
    countField.setBounds (ask.removeFromRight (countWidth));
    countLabel.setBounds (ask.removeFromRight (countLabelWidth));
    ask.removeFromRight (Space::s);
    kindBox.setBounds (ask.removeFromRight (kindWidth));
    ask.removeFromRight (Space::s);
    wordsField.setBounds (ask);
    area.removeFromTop (Space::s);

    area.removeFromTop (layOutInLines (area, characterButtons));
    area.removeFromTop (Space::s);

    auto holds = area;
    holdLabel.setBounds (holds.removeFromLeft (holdLabelWidth).withHeight (buttonHeight));
    area.removeFromTop (layOutInLines (holds, holdButtons));
    area.removeFromTop (Space::s);

    auto switches = area.removeFromTop (controlHeight);
    distanceFader.setBounds (switches.removeFromRight (distanceWidth));
    distanceLabel.setBounds (switches.removeFromRight (distanceLabelWidth));
    switches.removeFromRight (Space::s);
    fitButton.setBounds (switches.removeFromLeft (switches.getWidth() / 2));
    tryButton.setBounds (switches);
    area.removeFromTop (Space::s);

    auto history = area.removeFromBottom (controlHeight);
    backButton.setBounds (history.removeFromLeft (historyWidth));
    history.removeFromLeft (Space::xs);
    forwardButton.setBounds (history.removeFromLeft (historyWidth));
    setLabel.setBounds (history.removeFromRight (distanceWidth));
    history.removeFromLeft (Space::s);
    message.setBounds (history);
    updateMessageTip();
    area.removeFromBottom (Space::s);

    viewport.setBounds (area);
    layOutCards();
}

void SoundGeneratorPanel::layOutCards()
{
    const auto width = std::max (leastCardWidth, viewport.getWidth() - viewport.getScrollBarThickness());
    const auto columns = std::max (1, (width + Space::m) / (leastCardWidth + Space::m));
    const auto cardWidth = (width - (columns - 1) * Space::m) / columns;
    constexpr auto cardHeight = waveHeight + Space::xs + buttonHeight;

    for (std::size_t place = 0; place < cards.size(); ++place)
        cards[place]->setBounds (((int) place % columns) * (cardWidth + Space::m), ((int) place / columns) * (cardHeight + Space::m),
                                 cardWidth, cardHeight);

    const auto rows = ((int) cards.size() + columns - 1) / columns;
    grid.setSize (width, std::max (0, rows * (cardHeight + Space::m) - Space::m));
}
} // namespace phazite::ui
