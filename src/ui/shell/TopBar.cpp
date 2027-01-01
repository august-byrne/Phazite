// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TopBar.h"
#include "devices/core/Clock.h"
#include "model/arrangement/TimelineModel.h"
#include "model/scripting/AssistantEdits.h"
#include "model/transport/TempoModel.h"
#include "player/mixer/PlayedLevels.h"
#include "player/transport/PlaybackModel.h"
#include "player/transport/RecordingModel.h"
#include "ui/components/ValueText.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/timeline/SongPlaceText.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <span>
#include <utility>

#include <PhaziteText/model-transport.h>
#include <PhaziteText/player-transport.h>
#include <PhaziteText/ui-shell.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace units = ::phazite::text::units;
namespace transportCommands = ::phazite::text::player::transport::commands::transport;

namespace
{
    // The farthest a place or a time can be typed.
    constexpr double latestBeat = 1.0e6, latestSeconds = 1.0e6;
} // namespace

void TopBar::JoinedButton::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    IconButton::paintButton (g, isHighlighted || (partner != nullptr && (partner->isOver() || partner->isDown())), isDown);
}

void TopBar::JoinedButton::buttonStateChanged()
{
    IconButton::buttonStateChanged();

    if (partner != nullptr)
        partner->repaint();
}

// Hears every press in the app while what the tempo stretches shows: one anywhere but on it or on the tempo field hides it.
struct TopBar::OutsideClick : public juce::MouseListener
{
    explicit OutsideClick (TopBar& b)
        : bar (b)
    {
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        for (auto* inside : std::initializer_list<juce::Component*> { &bar.tempoStretch, &bar.tempoField })
            if (e.originalComponent == inside || inside->isParentOf (e.originalComponent))
                return;

        bar.hideTempoStretch();
    }

    TopBar& bar;
};

TopBar::TopBar (CommandBridge& bridge, ComputerKeyboard& keyboard, ProjectContext& context)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 4.0),
      commands (bridge),
      computerKeyboard (keyboard),
      projectContext (context),
      playButton (words::topBar::play::play, Icon::play),
      captureButton (transportCommands::capture::name, Icon::capture),
      loopButton (::phazite::text::model::transport::commands::transport::loop::name, Icon::loop),
      keyboardButton (words::topBar::controls::keyboard, Icon::keyboard),
      recordButton (transportCommands::record::name, Icon::record),
      metronomeButton (transportCommands::metronome::name, Icon::metronome),
      recordMenuButton (words::topBar::controls::recordOptions, Icon::expanded),
      metronomeMenuButton (words::topBar::controls::metronomeOptions, Icon::expanded),
      tempoField (words::topBar::texts::tempo, minTempo, maxTempo, 1.0, 120.0),
      tempoStretch (bridge, context),
      outsideClick (std::make_unique<OutsideClick> (*this)),
      positionField (words::topBar::texts::playheadPosition, 0.0, latestBeat, 1.0, 0.0),
      timeField (words::topBar::texts::playheadTime, 0.0, latestSeconds, 1.0, 0.0),
      masterMeter (words::topBar::controls::masterLevel),
      masterVolume (Fader::Direction::horizontal, words::topBar::controls::masterVolume, decibelsToFaderPosition (0.0f)),
      compareButton (words::topBar::controls::compare),
      stopAssistant (words::topBar::assistant::stop),
      continueAssistant (words::topBar::assistant::letContinue)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::topBar::titles::transport);

    // Lessons point at controls by the commands they run (Lessons::Step::target).
    setButtonIntent (playButton, ButtonIntent::toggle);
    playButton.setComponentID ("transport.playStop");
    setButtonIntent (recordButton, ButtonIntent::toggle);
    recordButton.setComponentID ("transport.record");
    setButtonIntent (metronomeButton, ButtonIntent::toggle);
    metronomeButton.setComponentID ("transport.metronome");

    playButton.onClick = [this] { commands.invoke ("transport.playStop"); };
    recordButton.onClicked = [this] (bool isMenuClick)
    {
        // With nothing to record onto, a click offers what could record: a new track for an input.
        if (isMenuClick || ! isCommandEnabled ("transport.record"))
        {
            showRecordMenu();
            return;
        }

        commands.invoke ("transport.record");
        recordButton.setToggleState (isCommandTicked ("transport.record"), juce::dontSendNotification);
    };
    setButtonIntent (captureButton, ButtonIntent::act);
    captureButton.onClick = [this] { commands.invoke ("transport.capture"); };
    setButtonIntent (loopButton, ButtonIntent::toggle);
    loopButton.setToggleable (true); // so that a screen reader says whether it is on
    loopButton.onClick = [this] { commands.invoke ("transport.loop"); };
    metronomeButton.onClicked = [this] (bool isMenuClick)
    {
        if (isMenuClick)
        {
            showMetronomeMenu();
            return;
        }

        commands.invoke ("transport.metronome");
        metronomeButton.setToggleState (isCommandTicked ("transport.metronome"), juce::dontSendNotification);
    };
    setButtonIntent (keyboardButton, ButtonIntent::toggle);
    keyboardButton.onClick = [this] { commands.invoke ("input.computerKeyboard"); };

    // Each options arrow joined to its button's right, as one split button.
    setButtonIntent (recordMenuButton, ButtonIntent::open);
    recordMenuButton.onClick = [this] { showRecordMenu(); };
    recordMenuButton.setTooltip (words::topBar::tooltips::recordsOptionsTheCount);
    setButtonIntent (metronomeMenuButton, ButtonIntent::open);
    metronomeMenuButton.onClick = [this] { showMetronomeMenu(); };
    metronomeMenuButton.setTooltip (words::topBar::tooltips::theMetronomesOptions);

    for (auto [button, arrow] : { std::pair<JoinedButton*, JoinedButton*> { &recordButton, &recordMenuButton },
                                  std::pair<JoinedButton*, JoinedButton*> { &metronomeButton, &metronomeMenuButton } })
    {
        button->partner = arrow;
        arrow->partner = button;
        button->setConnectedEdges (juce::Button::ConnectedOnRight);
        arrow->setConnectedEdges (juce::Button::ConnectedOnLeft);
        arrow->setMouseClickGrabsKeyboardFocus (false);
        addAndMakeVisible (arrow);
    }

    // The tempo: each drag is one undo step, as are a typed tempo and each step of the wheel or the arrow keys.
    tempoField.textFromValueFunction = [] (double bpm) { return formatTempo (bpm); };
    tempoField.valueFromTextFunction = [this] (const juce::String& text) { return parseTempo (text).value_or (tempoField.getValue()); };
    tempoField.updateText();
    tempoField.onDragStart = [this]
    {
        tempo.beginGesture();
        showTempoStretch();
    };
    tempoField.onDragEnd = [this] { tempo.endGesture(); };
    tempoField.onDragCancelled = [this] { tempo.cancelGesture(); }; // Escape: the tempo as it was, nothing to redo
    tempoField.onValueChange = [this]
    {
        tempo.setValue (tempoField.getValue());
        showTempoStretch();
    };
    tempoField.setTooltip (words::topBar::tooltips::tempoInBeatsPer);

    setButtonIntent (timeSignatureButton, ButtonIntent::open);
    timeSignatureButton.setTitle (words::topBar::titles::timeSignature);
    timeSignatureButton.setTooltip (words::topBar::tooltips::timeSignatureTheBeats);
    timeSignatureButton.onClick = [this] { showTimeSignatureMenu(); };

    // Where the playhead is, in bars and in time: dragged, scrolled or typed, each takes it there. A drag silences the song
    // meanwhile, as dragging the playhead along a ruler does, and it plays on from where the drag ends.
    positionField.textFromValueFunction = [this] (double beat)
    { return formatBarPosition (getBars (projectContext), BeatPosition::fromBeats (beat)); };
    positionField.valueFromTextFunction = [this] (const juce::String& text)
    { return parseBarPosition (getBars (projectContext), text).value_or (BeatPosition::fromBeats (positionField.getValue())).inBeats(); };
    positionField.onValueChange = [this]
    {
        if (! draggedWhileRecording)
            movePlayhead (projectContext, BeatPosition::fromBeats (positionField.getValue()));
    };
    positionField.setTooltip (words::topBar::tooltips::whereThePlayheadIs);
    timeField.textFromValueFunction = [] (double seconds) { return formatSongTime (seconds); };
    timeField.valueFromTextFunction = [this] (const juce::String& text) { return parseSongTime (text).value_or (timeField.getValue()); };
    timeField.onValueChange = [this]
    {
        if (! draggedWhileRecording)
            movePlayhead (projectContext, getBeatAtSeconds (projectContext, timeField.getValue()));
    };
    timeField.setTooltip (words::topBar::tooltips::whereThePlayheadIs2);

    for (auto* field : { &positionField, &timeField })
    {
        // While a take records, a drag takes the playhead only where it is let go: each move would end the take where it
        // is and start another (phazite::movePlayhead()), as a drag along the ruler would, which its press alone moves.
        field->onDragStart = [this, field]
        {
            playheadAtDrag = getPlayheadBeat (projectContext);
            playStartAtDrag = getPlayStart (projectContext);
            draggedWhileRecording = isRecording (projectContext);
            fieldValueAtDrag = field->getValue();
            pausedForPositionDrag = pausePlayback (projectContext);
        };

        // Escape during the drag: the playhead where it was, playing on from there if it played, and Stop going back where
        // it went before (no undo step is involved). While a take records, the drag hasn't moved it.
        field->onDragCancelled = [this]
        {
            if (std::exchange (draggedWhileRecording, false))
                return;

            movePlayhead (projectContext, playheadAtDrag);

            if (std::exchange (pausedForPositionDrag, false))
                resumePlayback (projectContext);

            setPlayStart (projectContext, playStartAtDrag);
        };

        field->onDragEnd = [this, field]
        {
            if (std::exchange (draggedWhileRecording, false) && isRecording (projectContext)
                && ! juce::exactlyEqual (field->getValue(), fieldValueAtDrag))
                movePlayhead (projectContext, field == &positionField ? BeatPosition::fromBeats (positionField.getValue())
                                                                      : getBeatAtSeconds (projectContext, timeField.getValue()));

            if (std::exchange (pausedForPositionDrag, false))
                resumePlayback (projectContext);
        };
        field->updateText();
        addAndMakeVisible (field);
    }

    // While the song plays, at each frame of the display: where the playhead is heard then.
    positionFrames = juce::VBlankAttachment (this,
                                             [this] (double seconds)
                                             {
                                                 if (projectContext.hasProject() && isPlaying (projectContext))
                                                     updatePosition (seconds * 1000.0);
                                             });
    refreshTooltips();

    showAsDecibels (masterVolume);
    masterVolume.setTooltip (words::topBar::tooltips::theVolumeOfEverything);

    // Clicking these buttons leaves the keyboard focus where it was; Tab still reaches them.
    for (auto* button : std::initializer_list<juce::Button*> { &playButton, &recordButton, &captureButton, &loopButton, &metronomeButton,
                                                               &timeSignatureButton, &keyboardButton })
    {
        button->setMouseClickGrabsKeyboardFocus (false);
        addAndMakeVisible (button);
    }

    for (auto* c : std::initializer_list<juce::Component*> { &tempoField, &masterMeter, &masterVolume })
        addAndMakeVisible (c);

    // A/B, and nothing hidden: while a version is open in the song's place, or its bounce heard, the bar says so.
    setButtonIntent (compareButton, ButtonIntent::toggle);
    compareButton.setTitle (words::topBar::titles::aB);
    compareButton.setMouseClickGrabsKeyboardFocus (false);
    compareButton.onClick = [this] { commands.invoke ("version.compare"); };
    addChildComponent (compareButton);

    hearing.setTitle (words::topBar::titles::hearing);
    hearing.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
    hearing.setJustificationType (juce::Justification::centredLeft);
    hearing.setTooltip (words::topBar::tooltips::aVersionIsOpen (getCommandName (commands, "version.backToNow")));
    addChildComponent (hearing);

    // While an AI client edits the song: that it does, and Stop.
    assistantEditing.setTitle (words::topBar::assistant::title);
    assistantEditing.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
    assistantEditing.setJustificationType (juce::Justification::centredLeft);
    addChildComponent (assistantEditing);

    setButtonIntent (stopAssistant, ButtonIntent::act);
    stopAssistant.setTitle (words::topBar::assistant::stop);
    stopAssistant.setMouseClickGrabsKeyboardFocus (false);
    stopAssistant.onClick = [this] { commands.invoke ("ai.stopEditing"); };
    addChildComponent (stopAssistant);

    // Once Stop has stopped the AI apps: that they are, and Continue in Stop's place, which the second press of a double-click
    // on Stop doesn't reach.
    setButtonIntent (continueAssistant, ButtonIntent::act);
    continueAssistant.setTitle (words::topBar::assistant::letContinue);
    continueAssistant.setMouseClickGrabsKeyboardFocus (false);
    continueAssistant.onClick = [this]
    {
        if (juce::Time::getMillisecondCounter() - continueShownAt >= (juce::uint32) juce::MouseEvent::getDoubleClickTimeout())
            commands.invoke ("ai.letContinue");
    };
    addChildComponent (continueAssistant);

    lookAndFeelChanged();
    projectContext.addListener (this);
    projectChanged();
}

void TopBar::versionsChanged()
{
    updateCompare();
    updateAssistant(); // the AI's branch renamed: the label's tooltip names it
}

void TopBar::assistantChanged()
{
    updateAssistant();
}

void TopBar::updateAssistant()
{
    const auto editing = getAssistantEditing (projectContext);
    const auto stopped = ! editing.has_value() && areAssistantAppsStopped (projectContext);
    juce::String text, tip, stopTip;

    if (editing.has_value())
    {
        juce::String branchName;

        for (const auto& branch : getBranches (projectContext))
            if (branch.id == editing->branch)
                branchName = branch.name;

        text = words::topBar::assistant::editing (editing->client);
        tip = words::topBar::assistant::editingTip (branchName);
        stopTip = withShortcut (commands, words::topBar::assistant::stopTip (editing->client), "ai.stopEditing");
    }
    else if (stopped)
    {
        text = words::topBar::assistant::appsStopped;
        tip = words::topBar::assistant::appsStoppedTip;
    }

    if (assistantEditing.getTooltip() != tip)
        assistantEditing.setTooltip (tip);

    if (stopAssistant.getTooltip() != stopTip)
        stopAssistant.setTooltip (stopTip);

    const auto continueTip = withShortcut (commands, words::topBar::assistant::letContinueTip, "ai.letContinue");

    if (continueAssistant.getTooltip() != continueTip)
        continueAssistant.setTooltip (continueTip);

    if (stopped && ! continueAssistant.isVisible())
        continueShownAt = juce::Time::getMillisecondCounter();

    const auto shown = editing.has_value() || stopped;
    const auto changed = assistantEditing.getText() != text || assistantEditing.isVisible() != shown;
    assistantEditing.setText (text, juce::dontSendNotification);
    assistantEditing.setVisible (shown);
    stopAssistant.setVisible (editing.has_value());
    continueAssistant.setVisible (stopped);

    if (changed)
        resized();
}

int TopBar::getAssistantWidth() const
{
    if (assistantEditing.getText().isEmpty())
        return 0;

    return juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (assistantEditing.getFont(), assistantEditing.getText())))
           + 2 * Space::xs;
}

void TopBar::updateCompare()
{
    // What is heard while it isn't the song (a version open in its place, or a version's bounce), seen with the Versions view
    // closed too; and A/B lit meanwhile, saying what a press does.
    juce::String text = describeOpenVersion (projectContext);
    const auto opened = text.isNotEmpty();

    if (! opened)
        text = describeHearing (projectContext);

    if (text.isEmpty())
        text = getCompareProblem (projectContext); // why the last press couldn't open B

    if (hearing.getText() != text)
        hearing.setText (text, juce::dontSendNotification);

    // A/B only while there is something to compare: a version that can be opened (or one open, or a bounce heard); greyed while
    // a version open can't be left yet (a render has it), its tooltip saying why.
    const auto wasShown = std::pair (compareButton.isVisible(), hearing.isVisible());
    hearing.setVisible (text.isNotEmpty());
    compareButton.setVisible (opened || canCompare (projectContext));
    compareButton.setEnabled (canCompare (projectContext));

    if (std::pair (compareButton.isVisible(), hearing.isVisible()) != wasShown)
        resized();

    compareButton.setToggleState (opened || getHeardVersion (projectContext).isNotEmpty(), juce::dontSendNotification);

    if (const auto tip = withShortcut (commands, describeCompare (projectContext), "version.compare"); compareButton.getTooltip() != tip)
        compareButton.setTooltip (tip);
}

TopBar::~TopBar()
{
    hideTempoStretch();
    projectContext.removeListener (this);
}

void TopBar::projectChanged()
{
    timeSignatureField.close();              // what is typed in it was for the last one
    tempo = getTempoHandle (projectContext); // ends a drag of the closing project's tempo
    masterVolumeAttachment.setParameter (getMasterVolume (projectContext));
    masterMeter.setSource (getMasterLevel (projectContext));
    tick();
    versionsChanged();
}

void TopBar::refreshTooltips()
{
    playButton.setTooltip (withShortcut (commands, words::topBar::texts::playOrStop, "transport.playStop"));
    refreshRecordTooltip();
    captureButton.setTooltip (withShortcut (commands, words::topBar::texts::captureTurnsWhatYou, "transport.capture"));
    loopButton.setTooltip (withShortcut (commands, words::topBar::texts::loopAtTheEnd, "transport.loop"));
    metronomeButton.setTooltip (withShortcut (commands, words::topBar::texts::metronomeClicksOnEvery, "transport.metronome"));

    shownKeyboardState = -1; // its tooltip names a shortcut too
    updateKeyboardButton();
    updateCompare();
    updateAssistant();
}

void TopBar::updateKeyboardButton()
{
    const bool on = computerKeyboard.isEnabled();
    const auto lowestNote = computerKeyboard.getLowestNote(), velocity = computerKeyboard.getVelocity();
    const auto state = (on ? 1 : 0) + 2 * lowestNote + 256 * velocity; // lowestNote < 128
    const auto layout = computerKeyboard.getLayout().getFingerprint(); // the tooltip names the keys as the layout types them

    if (state == shownKeyboardState && layout == shownKeyboardLayout)
        return;

    shownKeyboardLayout = layout;

    shownKeyboardState = state;
    const auto from = juce::MidiMessage::getMidiNoteName (lowestNote, true, true, 4); // C4 is middle C

    keyboardButton.setToggleState (on, juce::dontSendNotification);
    keyboardButton.setButtonText (on ? from : juce::String (units::toggle::off));
    keyboardButton.setTooltip (withShortcut (
        commands,
        on ? juce::String (words::topBar::keyboard::onTip (computerKeyboard.getWhiteKeysText(), from, computerKeyboard.getBlackKeysText(),
                                                           computerKeyboard.getOctaveKeysText(), computerKeyboard.getVelocityKeysText(),
                                                           velocity))
           : juce::String (words::topBar::keyboard::offTip),
        "input.computerKeyboard"));
}

bool TopBar::isEditing (const NumberField& field) const
{
    const auto* focused = juce::Component::getCurrentlyFocusedComponent();
    return field.isMouseButtonDown() || (dynamic_cast<const juce::TextEditor*> (focused) != nullptr && field.isParentOf (focused));
}

void TopBar::updatePosition (std::optional<double> frameMilliseconds)
{
    const auto open = projectContext.hasProject();
    positionField.setEnabled (open);
    timeField.setEnabled (open);

    if (! open)
        return;

    // Where the playhead is heard at the frame shown while playing, or where playback starts while stopped; each field's
    // value only as fine as it shows it, so that it repaints only when what it says changes.
    const auto beat =
        frameMilliseconds.has_value() ? getHeardPlayheadBeat (projectContext, *frameMilliseconds) : getPlayheadBeat (projectContext);

    if (! isEditing (positionField))
        positionField.setValue (std::floor (beat.inBeats() / sixteenthBeats + 1.0e-9) * sixteenthBeats, juce::dontSendNotification);

    if (! isEditing (timeField))
        timeField.setValue (std::floor (getSecondsAt (projectContext, beat) * 10.0 + 1.0e-6) / 10.0, juce::dontSendNotification);
}

void TopBar::updateTempo()
{
    const auto open = projectContext.hasProject();
    tempoField.setEnabled (tempo.isValid());
    timeSignatureButton.setEnabled (open);

    if (! tempo.isValid() || ! open)
        return;

    // Not while it is dragged or typed in. (Its text box keeps the keyboard focus after a click, typing or not.)
    const auto* focused = juce::Component::getCurrentlyFocusedComponent();
    const auto typing = dynamic_cast<const juce::TextEditor*> (focused) != nullptr && tempoField.isParentOf (focused);

    if (! tempo.isInGesture() && ! typing)
        tempoField.setValue (tempo.getValue(), juce::dontSendNotification);

    // Where the playhead is, as the tempo's.
    timeSignatureButton.setButtonText (formatTimeSignature (getTimeSignatureAt (projectContext, getPlayheadBeat (projectContext))));

    // What the tempo stretches goes once the tempo has stayed as it is a while, and isn't being typed or pointed at.
    if (tempoStretch.isVisible())
    {
        if (tempo.isInGesture() || typing || tempoStretch.isMouseOverOrDragging (true) || tempoField.isMouseOverOrDragging (true))
            tempoStretchShownAt = devices::Clock::getMillisecondCounter();
        else if (devices::Clock::getMillisecondCounter() - tempoStretchShownAt > (juce::uint32) Shell::tempoStretchSeconds * 1000)
            hideTempoStretch();
        else
            tempoStretch.update();
    }
}

void TopBar::showTempoStretch()
{
    // Over whatever is under the top bar, as wide as it needs, in the window.
    auto* window = getTopLevelComponent();
    const auto stretch = getTempoStretch (projectContext);

    if (window == nullptr || window == this || stretch.samples + stretch.patterns == 0)
        return;

    if (tempoStretch.getParentComponent() != window)
        window->addChildComponent (tempoStretch);

    const auto field = window->getLocalArea (&tempoField, tempoField.getLocalBounds());
    const auto width = std::min (Shell::tempoStretchWidth, window->getWidth());
    tempoStretch.setBounds (juce::jlimit (0, window->getWidth() - width, field.getX()), field.getBottom() + Space::xs, width,
                            tempoStretch.getIdealHeight());
    tempoStretch.update();
    tempoStretch.setVisible (true);
    tempoStretch.toFront (false);
    tempoStretchShownAt = devices::Clock::getMillisecondCounter();

    if (! std::exchange (hearsOutsideClicks, true))
        juce::Desktop::getInstance().addGlobalMouseListener (outsideClick.get());
}

void TopBar::hideTempoStretch()
{
    tempoStretch.setVisible (false);

    if (std::exchange (hearsOutsideClicks, false))
        juce::Desktop::getInstance().removeGlobalMouseListener (outsideClick.get());
}

void TopBar::showRecordMenu()
{
    juce::PopupMenu menu;

    if (! isCommandEnabled ("transport.record"))
        menu.addSectionHeader (words::topBar::menu::nothingRecordsYetArm);

    addCommandItems (menu, commands,
                     { "transport.record", "transport.recordAgain", "transport.countIn", "transport.preRoll", "transport.punch",
                       "transport.overdub", "transport.quantizeRecordings" });

    // A microphone or an instrument plugged in: a new track that records it, armed, the input chosen last first.
    auto& context = projectContext;
    auto inputs = getAudioInputs (context);
    const auto last = getLastInput (context);
    std::stable_partition (inputs.begin(), inputs.end(), [&last] (const AudioInput& input) { return input.id == last; });
    menu.addSeparator();

    if (inputs.empty())
    {
        menu.addItem (words::topBar::menu::recordAnInputOn, false, false, nullptr);
    }
    else
    {
        juce::PopupMenu choices;

        for (const auto& input : inputs)
            choices.addItem (input.name, [&context, id = input.id] { addTrackForInput (context, id); });

        menu.addSubMenu (words::topBar::menu::recordAnInputOn2, choices, context.hasProject());
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (recordButton));
}

void TopBar::refreshRecordTooltip()
{
    // What it records onto, as the tracks' arm switches show it, or what to do while it would record nothing.
    const auto text = recordTargets.isNotEmpty() ? juce::String (words::topBar::record::ontoTip (recordTargets))
                                                 : juce::String (words::topBar::record::nothingTip);
    recordButton.setTooltip (withShortcut (commands, text, "transport.record"));
}

void TopBar::showMetronomeMenu()
{
    juce::PopupMenu menu;
    addCommandItems (menu, commands, { "transport.metronome", "transport.countIn" });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (metronomeButton));
}

TypeTimeSignature TopBar::typeTimeSignature()
{
    return [safeThis = juce::Component::SafePointer<TopBar> (this)] (TimeSignature shown, std::function<void (TimeSignature)> then)
    {
        if (safeThis != nullptr)
            safeThis->timeSignatureField.open (safeThis->timeSignatureButton.getBounds(), shown, std::move (then));
    };
}

juce::PopupMenu TopBar::getTimeSignatureMenu()
{
    // As the tempo field's, of the one where the playhead is, or from its bar on.
    const auto playhead = getPlayheadBeat (projectContext);
    const auto bars = getBars (projectContext);
    const auto start = bars.getTimeSignatures()[bars.findTimeSignatureAt (playhead)].beat;
    return makeTimeSignatureMenu (projectContext, commands, playhead, bars.getBarAt (start), typeTimeSignature(), playhead);
}

void TopBar::showTimeSignatureMenu()
{
    if (projectContext.hasProject())
        getTimeSignatureMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (timeSignatureButton));
}

void TopBar::showTimeSignaturesFromPlayhead()
{
    if (projectContext.hasProject())
        makeTimeSignatureFromBarMenu (projectContext, getPlayheadBeat (projectContext), typeTimeSignature(), true)
            .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (timeSignatureButton));
}

bool TopBar::isCommandEnabled (const juce::String& commandID) const
{
    const auto* command = commands.getRegistry().find (commandID);
    return command != nullptr && CommandRegistry::isEnabled (*command);
}

bool TopBar::isCommandTicked (const juce::String& commandID) const
{
    const auto* command = commands.getRegistry().find (commandID);
    return command != nullptr && command->isTicked != nullptr && command->isTicked();
}

void TopBar::lookAndFeelChanged()
{
    recordButton.setColour (juce::TextButton::buttonOnColourId, getPalette (*this).danger);
    hearing.setColour (juce::Label::textColourId, getPalette (*this).focus); // which reads as text (4.5:1), as the accent may not
    assistantEditing.setColour (juce::Label::textColourId, getPalette (*this).focus);
}

void TopBar::paint (juce::Graphics& g)
{
    // On the window's frame, under the title bar, as one with it: the panels' cards begin under it.
    const auto& p = getPalette (*this);
    // Its ground, a plate (ui/theme/Materials.h).
    drawPlate (g, getLook (*this), p, { .kind = PlateKind::frame, .area = getLocalBounds().toFloat(), .fill = p.surface });

    // The display: one box from the tempo to the last readout shown, with a faint line between neighbours; the
    // readouts on it draw no box of their own (DisplayPart).
    const auto [readouts, count] = getShownReadouts();
    paintDisplay (g, *this, getDisplayArea(), std::span<const juce::Component* const> (readouts.data(), count));

    // Before the master's meter and volume, a speaker, that they are what is heard: the bar said nothing of whose they were.
    masterIcon.draw (g, masterIconArea.toFloat(), p.textMuted);
}

std::pair<std::array<const juce::Component*, 4>, size_t> TopBar::getShownReadouts() const
{
    std::array<const juce::Component*, 4> shown {};
    size_t count = 0;

    for (const auto* readout :
         std::initializer_list<const juce::Component*> { &tempoField, &timeSignatureButton, &positionField, &timeField })
        if (readout->isVisible())
            shown[count++] = readout;

    return { shown, count };
}

juce::Rectangle<int> TopBar::getDisplayArea() const
{
    const auto [readouts, count] = getShownReadouts();

    if (count == 0)
        return {};

    return readouts[0]->getBounds().getUnion (readouts[count - 1]->getBounds());
}

void TopBar::resized()
{
    // Along its top, under the title bar's controls, with the room under them that Shell::transportBarHeight keeps: groups of
    // controls Shell::transportGroupGap apart, the controls in a group Shell::transportGap apart, a button and its options
    // arrow joined as one control. From the left: play, record and capture; the loop and the metronome; the tempo and the
    // time signature; where the playhead is; A/B. From the right: the computer keyboard; the master's volume and meter, after a
    // speaker.
    using Shell::transportGap, Shell::transportGroupGap;
    const auto button = Shell::transportButtonWidth, arrow = Shell::transportArrowWidth;
    auto area = getLocalBounds().reduced (Space::s, 0).removeFromTop (controlHeight);
    const auto place = [&area] (juce::Component& control, int gapBefore, int width)
    {
        area.removeFromLeft (gapBefore);
        control.setBounds (area.removeFromLeft (width));
    };

    place (playButton, 0, button);
    place (recordButton, transportGap, button);
    place (recordMenuButton, 0, arrow);
    place (captureButton, transportGap, button);

    place (loopButton, transportGroupGap, button);
    place (metronomeButton, transportGap, button);
    place (metronomeMenuButton, 0, arrow);

    place (tempoField, transportGroupGap, Shell::transportTempoWidth);
    place (timeSignatureButton, transportGap, Shell::transportTimeSignatureWidth);

    keyboardButton.setBounds (area.removeFromRight (Shell::transportKeyboardWidth));
    area.removeFromRight (transportGroupGap);
    masterVolume.setBounds (area.removeFromRight (Shell::transportVolumeWidth));
    area.removeFromRight (transportGap);
    masterMeter.setBounds (
        area.removeFromRight (Shell::transportMeterWidth).withSizeKeepingCentre (Shell::transportMeterWidth, Shell::transportMeterHeight));
    area.removeFromRight (transportGap);
    masterIconArea = area.removeFromRight (Shell::transportMasterIconSize)
                         .withSizeKeepingCentre (Shell::transportMasterIconSize, Shell::transportMasterIconSize);
    area.removeFromRight (transportGroupGap); // the least room before the master's group

    // Where the playhead is, while there is room for it before what compares versions: in a narrow window the time goes
    // first, then the bars, as VS Code's status bar drops its items.
    const auto displayBefore = getDisplayArea();
    const auto assistantButtonWidth = continueAssistant.isVisible() ? Shell::transportContinueWidth : Shell::transportStopWidth;
    const auto assistantRoom = assistantEditing.isVisible() ? getAssistantWidth() + transportGap + assistantButtonWidth : 0;
    const auto comparing = compareButton.isVisible() || hearing.isVisible() || assistantEditing.isVisible();
    const auto compareRoom =
        comparing ? transportGroupGap + Shell::transportCompareWidth + (assistantRoom > 0 ? transportGap + assistantRoom : 0) : 0;
    const auto showsPosition = area.getWidth() >= transportGroupGap + Shell::transportPositionWidth + compareRoom;
    const auto showsTime =
        area.getWidth() >= transportGroupGap + Shell::transportPositionWidth + transportGap + Shell::transportTimeWidth + compareRoom;
    positionField.setVisible (showsPosition);
    timeField.setVisible (showsTime);

    if (showsPosition)
        place (positionField, transportGroupGap, Shell::transportPositionWidth);

    if (showsTime)
        place (timeField, transportGap, Shell::transportTimeWidth);

    // A readout shown or hidden with the bar's size unchanged (A/B coming or going) repaints only its own place: the box and
    // dividers paint() draws around the readouts are drawn again whole.
    if (const auto displayNow = getDisplayArea(); displayNow != displayBefore)
        repaint (displayBefore.getUnion (displayNow));

    // A/B, what an AI edits and its Stop (or that AI apps are stopped, and Continue), and what is heard beside them.
    if (! comparing)
        return;

    area.removeFromLeft (transportGroupGap);

    if (compareButton.isVisible())
    {
        compareButton.setBounds (area.removeFromLeft (Shell::transportCompareWidth));
        area.removeFromLeft (transportGap);
    }

    if (assistantEditing.isVisible())
    {
        assistantEditing.setBounds (
            area.removeFromLeft (juce::jmin (getAssistantWidth(), juce::jmax (0, area.getWidth() - assistantButtonWidth))));
        (continueAssistant.isVisible() ? continueAssistant : stopAssistant).setBounds (area.removeFromLeft (assistantButtonWidth));
        area.removeFromLeft (transportGap);
    }

    hearing.setBounds (area);
}

void TopBar::tick()
{
    const auto open = projectContext.hasProject();
    const bool playing = isPlaying (projectContext);

    // The play button shows what clicking it does, and screen readers say so.
    static const juce::String stopTitle (words::topBar::play::stop), playTitle (words::topBar::play::play);

    if (const auto& title = playing ? stopTitle : playTitle; playButton.getTitle() != title)
    {
        playButton.setTitle (title);
        playButton.setIcon (playing ? Icon::stop : Icon::play);
    }

    playButton.setEnabled (open);
    recordButton.setEnabled (open); // with nothing to record onto, a click offers what could record (showRecordMenu())
    recordButton.setToggleState (isCommandTicked ("transport.record"), juce::dontSendNotification);
    recordMenuButton.setEnabled (open);
    metronomeMenuButton.setEnabled (open);

    if (const auto targets = open ? describeRecordTargets (projectContext) : juce::String(); targets != recordTargets)
    {
        recordTargets = targets;
        refreshRecordTooltip();
    }
    captureButton.setEnabled (isCommandEnabled ("transport.capture"));
    loopButton.setEnabled (open);
    loopButton.setToggleState (isLoopOn (projectContext), juce::dontSendNotification);
    metronomeButton.setEnabled (open);
    metronomeButton.setToggleState (isCommandTicked ("transport.metronome"), juce::dontSendNotification);
    updateTempo();

    if (! playing) // while it plays, the display's frames move it (positionFrames)
        updatePosition();

    updateKeyboardButton();

    masterVolumeAttachment.update();
}
} // namespace phazite::ui
