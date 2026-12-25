// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "TempoStretchPanel.h"
#include "TransportDisplay.h"
#include "model/mixer/MixerModel.h"
#include "model/project/ProjectContext.h"
#include "model/transport/TransportModel.h"
#include "model/versions/VersionsModel.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/ComputerKeyboard.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/timeline/TimeSignatureMenu.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <optional>
#include <utility>

namespace phazite::ui
{
// The transport bar, under the title bar (TitleBar.h), its controls in groups: play, record and capture; the loop and the
// metronome; the tempo and the time signature; where the playhead is; A/B, while there is a version to compare with, and
// while an AI client edits the song, that it does ("LM Studio is editing") with a Stop button; and at its right the master
// level and volume, and the computer keyboard. (A key is a track's, so the piano roll shows it; how busy the engine is and
// Low Latency, which is set once and left, the status bar.) What an AI edits shows here because the transport bar is where
// Phazite already says the song isn't the user's own Now (a version open, A/B), it is in sight in every view, and the
// status bar names no branch (the owner's decision, 2026-12-12).
class TopBar : public juce::Component,
               private ProjectContext::Listener,
               private DisplayTicker::Display
{
public:
    TopBar (CommandBridge&, ComputerKeyboard&, ProjectContext&);
    ~TopBar() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override; // the record button is red while recording

    // Puts the current shortcuts into the tooltips; call after adding commands or changing keymap.
    void refreshTooltips();

    // What it does at each of its ticks, done now: for tests, which hold the clock its tempo panel goes by
    // (devices/core/Clock.h) and tick it as they move the clock on.
    void tickNow() { tick(); }

    // The transport's display's box, from the tempo to the last readout shown (paint() draws it; empty while none shows).
    juce::Rectangle<int> getDisplayArea() const;

    // The menu of the time signature where the playhead is, which its button opens; and the list for one from the bar the
    // playhead is in on, which the command "transport.addTimeSignatureChange" opens at the button. And where one is typed.
    juce::PopupMenu getTimeSignatureMenu();
    void showTimeSignaturesFromPlayhead();
    const TimeSignatureField& getTimeSignatureField() const noexcept { return timeSignatureField; }

private:
    CommandBridge& commands;
    ComputerKeyboard& computerKeyboard;
    ProjectContext& projectContext;

    // A button joined to another as one control, a button and its options arrow: under the pointer, both are lit.
    struct JoinedButton : public IconButton
    {
        using IconButton::IconButton;
        juce::Button* partner = nullptr;

        void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;
        void buttonStateChanged() override; // the partner lit, or not, with it
    };

    // A transport button whose right-click opens its options, rather than clicking it.
    struct OptionsButton : public JoinedButton
    {
        using JoinedButton::clicked;
        using JoinedButton::JoinedButton;
        std::function<void (bool isMenuClick)> onClicked;

        void clicked (const juce::ModifierKeys& mods) override
        {
            if (onClicked != nullptr)
                onClicked (mods.isPopupMenu());
        }
    };

    IconButton playButton, captureButton, loopButton, keyboardButton;
    OptionsButton recordButton, metronomeButton;

    // Record's and the metronome's options, which a right-click also opens: an arrow joined to each, as a split button's
    // (the owner's UX audit, 2026-11-12: nothing showed they were there), as Ableton Live has its metronome's pull-down
    // switch beside it.
    JoinedButton recordMenuButton, metronomeMenuButton;

    // The tempo, the time signature, where the playhead is and its time are one display (TransportDisplay.h), which
    // paint() draws under them (paintDisplay()).
    DisplayField tempoField;              // dragged, scrolled or typed, a drag being one undo step
    TempoHandle tempo;                    // the open project's, which owns those steps
    TempoStretchPanel tempoStretch;       // what a tempo change stretches, under the field while the tempo changes
    juce::uint32 tempoStretchShownAt = 0; // when it was shown, or last still in use

    // While that shows, a press anywhere but on it or the tempo field hides it, as a popup goes (the field may keep the keys).
    struct OutsideClick;
    std::unique_ptr<OutsideClick> outsideClick;
    bool hearsOutsideClicks = false;
    DisplayButton timeSignatureButton; // the time signature where the playhead is, and its menu (TimeSignatureMenu.h)
    TimeSignatureField timeSignatureField { *this };
    TypeTimeSignature typeTimeSignature();

    // Where the playhead is (the owner's UX audit, 2026-11-12: it showed nowhere): in bars, beats and sixteenths from 1
    // ("17.3.2"), as Ableton Live's Arrangement Position counts, and in minutes and seconds from the song's start ("1:23.4"), as
    // Logic Pro's display and Bitwig's show both. Each is dragged, scrolled or clicked and typed in, as the tempo is, and moves
    // the playhead there; a drag silences the song meanwhile, as dragging the playhead along a ruler does. While the song
    // plays they follow the playhead at each frame of the display, each repainting only when what it says changes.
    DisplayField positionField, timeField;
    juce::VBlankAttachment positionFrames;
    bool pausedForPositionDrag = false;
    BeatPosition playheadAtDrag, playStartAtDrag; // as a drag of the position or the time began, which Escape puts back
    bool draggedWhileRecording = false;           // a drag begun while a take records, which moves the playhead as it ends
    double fieldValueAtDrag = 0.0;
    // The display's readouts shown, from the tempo on, and how many there are.
    std::pair<std::array<const juce::Component*, 4>, size_t> getShownReadouts() const;
    void updatePosition (std::optional<double> frameMilliseconds = {});
    bool isEditing (const NumberField&) const; // dragged or typed in: what it shows is what is being set
    TintedIcon masterIcon { Icon::volume };    // before the master's meter: what is heard
    juce::Rectangle<int> masterIconArea;
    LevelMeter masterMeter;
    Fader masterVolume;
    ParameterAttachment masterVolumeAttachment { masterVolume };
    int shownKeyboardState = -1;          // what the keyboard button shows, to update it only on changes
    juce::uint32 shownKeyboardLayout = 0; // and the layout its tooltip names the keys of (KeyboardLayout::getFingerprint())

    // A/B (version.compare): a press hears the last version's bounce in place of the song, at the same point and as loud, and
    // another the song again; lit while it is heard, or bounced to be; shown only while there is a version to compare with, so
    // that the bar has nothing on it that can't be used. And beside it what is heard ("Hearing: Verse 2"), or bounced to be,
    // while that isn't the song: nothing hidden.
    juce::TextButton compareButton;
    juce::Label hearing;
    void updateCompare();

    // While an AI client edits the song (model/scripting/AssistantEdits.h): "LM Studio is editing", its tooltip naming the
    // branch its changes go on, and Stop (ai.stopEditing), beside A/B; then, until the user lets the AI apps it stopped change
    // the song again, "AI apps stopped" and Continue (ai.letContinue); updated as the project context says it changed.
    juce::Label assistantEditing;
    juce::TextButton stopAssistant, continueAssistant;
    juce::uint32 continueShownAt = 0; // in milliseconds, as juce::Time::getMillisecondCounter() counts them
    void updateAssistant();
    int getAssistantWidth() const; // the label's room (its text and a margin each side) while it has text; none otherwise

    void projectChanged() override;   // the tempo, the master volume and the meter follow the open project
    void versionsChanged() override;  // which version is heard, and the AI branch's name
    void assistantChanged() override; // an AI began editing, made a change or stopped
    // The readouts, about four times a second (every eighth tick of the displays' ticker) while it shows; only changes repaint.
    void tick() override;
    void updateKeyboardButton();
    void updateTempo();
    void showTempoStretch(); // what the tempo stretches, as it starts to change
    void hideTempoStretch();
    // Record's menu: the recording commands, and a new track for one of the audio device's inputs, armed (as FL Studio's record
    // button asks what to record): what a click on Record opens while nothing would record. Its tooltip says what it records
    // onto (player/transport/RecordingModel.h: describeRecordTargets()), as the tracks' arm switches show it.
    void showRecordMenu();
    juce::String recordTargets;
    void refreshRecordTooltip();
    void showMetronomeMenu();
    void showTimeSignatureMenu();
    bool isCommandTicked (const juce::String& commandID) const;
    bool isCommandEnabled (const juce::String& commandID) const;
};
} // namespace phazite::ui
