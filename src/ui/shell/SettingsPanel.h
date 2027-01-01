// SPDX-License-Identifier: AGPL-3.0-or-later
// The Settings, as VS Code's Settings editor (docs/vscode-look.md, "Settings"), in a card over the main window as VS Code's
// modal editor (ui/components/ModalCard.h; MainWindow::showSettings()): a search field across the top, with its count, Clear
// and Filter at its right end; under it, at the left, the table of contents (the groups, and Shortcuts set apart at its foot),
// a sash that sizes it, and at the right one scrolling list of every setting under its group's title. A setting is a row: its
// group and name ("Audio: Driver"), a sentence or two of what it does, and its control (a tick box with its sentence beside
// it, a list to pick from, a number, a button), in the settings' own colours. The row under the pointer or focused last is
// washed; one changed from its default has the modified line at its left, and its menu (its gear, a right-click, Shift+F9 or
// Shift+F10) has Reset Setting. Shortcuts shows the keymap and every command's keys (ShortcutsEditor.h) in the list's place.
// Narrower than the table of contents and the list at their least, the table of contents hides, and a button at the search's
// left (Contents, Phazite's own) lists the groups and Shortcuts in a menu instead. It is opaque, on the editor's background,
// as the card's body is (ModalCard.h).
#pragma once

#include "PanelLayout.h"
#include "ShortcutsEditor.h"
#include "model/project/ProjectContext.h"
#include "player/engine/EngineContext.h"
#include "player/mixer/PlayedLevels.h"
#include "services/Settings.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/ComputerKeyboard.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
class AiControl;
class ChatSetup;
class ModelStore;
} // namespace phazite

namespace phazite::ui
{
//==============================================================================
// What the audio settings say about delay, a sentence a line (docs/design.md, section 20): how long a note played takes to
// sound, from the output's buffer and latency and the song's delay compensation; whether low latency is on; and that an
// audio interface's ASIO driver gives less. And, apart, the warning that the output is Bluetooth, if it is. lowLatencyName is
// the name of the command that turns low latency on (transport.lowLatency), which the lines name.
struct DelayDescription
{
    juce::StringArray lines;
    juce::String warning;
};

DelayDescription describeDelay (const EngineContext::AudioOutput&, const DelayCompensation&, bool lowLatency, bool hasAsioDrivers,
                                const juce::String& lowLatencyName);

// The sizes the interface takes (MainWindow: View > Larger Interface and Smaller Interface step through them, and the
// Settings window's Interface Size picks one).
inline constexpr std::array<float, 8> interfaceScales { 0.75f, 0.9f, 1.0f, 1.1f, 1.25f, 1.5f, 1.75f, 2.0f };
static_assert (juce::exactlyEqual ((double) interfaceScales.front(), Settings::interfaceScale.range.least)
                   && juce::exactlyEqual ((double) interfaceScales.back(), Settings::interfaceScale.range.greatest),
               "the setting's range is the least and greatest of these");

//==============================================================================
// The settings' groups, in the order the table of contents lists them; Shortcuts is a page of its own, last. The panel tells
// them by these, never by the titles they show.
enum class SettingsGroup
{
    audio,
    midi,
    recording,
    appearance,
    help,
    editing,
    files,
    versions,
    startup,
    updates,
    privacy,
    models,
    assistant,
    aiControl,
    shortcuts
};

// A group's title, as the list and the table of contents show it.
juce::String getGroupName (SettingsGroup);

//==============================================================================
// One setting's row (SettingsPanel). Its group, name and description; its control, which it owns: a tick box (made with
// makeSwitch(), its sentence the description, beside it, a click on which switches it too), or any other control under the
// description; or none, for a row that only says something. A note under the control says why the last choice failed, in
// the warning colour; a warning row says all of it so. Its control takes the settings' colours (Palette::settingsDropdown,
// settingsField, checkbox...), set again as the theme changes. Disabled (a switch whose command can't run now), it is greyed,
// its words fainter (SettingsTint::disabledAlpha), and neither its control nor Reset Setting acts.
class SettingRow : public juce::Component
{
public:
    SettingRow (SettingsGroup group, const juce::String& title, const juce::String& description);
    ~SettingRow() override;

    const SettingsGroup group;
    const juce::String title;

    juce::String getDescriptionText() const { return description; }
    void setDescriptionText (const juce::String&);
    juce::String getNote() const { return note; }
    void setNote (const juce::String&);
    void setWarning (bool); // the description in the warning colour
    bool isWarning() const noexcept { return warning; }

    juce::ToggleButton& makeSwitch();
    void setControl (std::unique_ptr<juce::Component>, int width);
    juce::Component* getControl() const noexcept { return control.get(); }
    bool isSwitch() const noexcept { return switchRow; }

    // What it shows now, from what it is a setting of; whether it differs from its default; and Reset Setting, which puts the
    // default back (none: no menu, no modified line).
    std::function<void()> refresh;
    std::function<bool()> isModified;
    std::function<void()> reset;

    // Calls refresh, and repaints the row where its modified line comes or goes.
    void update();

    // Whether the row is there at all (a device's channels are only where it has them), and whether a search finds it: each
    // word in its name, its description or its group; and whether it differs from its default now.
    void setAvailable (bool);
    bool isAvailable() const noexcept { return available; }
    bool matches (const juce::StringArray& words) const;
    bool isModifiedNow() const { return isModified != nullptr && isModified(); }

    // How far in its contents start from the list's left side: SettingsTint::rowInset, or narrowRowInset where the table of
    // contents is hidden. Its height for a width.
    void setLeftInset (int);
    int getHeightForWidth (int width) const;

    juce::PopupMenu getMenu(); // Reset Setting, enabled while it is modified
    juce::Button& getGearButton() noexcept;

    // How many times its menu has shown, from its gear, a right-click or the keys: for tests, as a menu shown is gone again
    // at once where the program isn't the foreground one.
    int getMenusShown() const noexcept { return menusShown; }

    // The row focused last (VS Code's list's focused row): washed, its gear shown, until another row is focused; outlined while
    // the keyboard focus is in it. Under the pointer, washed less.
    void setFocusedRow (bool);
    bool isFocusedRow() const noexcept { return focusedRow; }
    bool isHighlighted() const noexcept { return hovered || focusedRow; }

    // As the keyboard focus comes to one of its controls: the panel makes it the focused row and scrolls it into view.
    std::function<void (SettingRow&)> onFocused;

    void paint (juce::Graphics&) override;
    void resized() override;
    void enablementChanged() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void focusOfChildComponentChanged (FocusChangeType) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    juce::String description, note;
    bool warning = false, available = true, switchRow = false, hovered = false, focused = false, focusedRow = false, shownModified = false;
    std::unique_ptr<juce::Component> control;
    int controlWidth = 0, leftInset = SettingsTint::rowInset, menusShown = 0;
    std::unique_ptr<juce::Button> gear;
    struct HoverWatch; // hears the pointer come and go over its controls too, for its wash
    std::unique_ptr<HoverWatch> hoverWatch;

    juce::Rectangle<int> getContents() const;        // inside the list's sides
    juce::Rectangle<int> getDescriptionArea() const; // beside a switch's tick box, or under the name
    int getTextHeight (const juce::String&, int width) const;
    void updateHover();
    void showMenu();
    void controlsChanged(); // its control's title and description, as the row's
};

//==============================================================================
// The Shortcuts page: the keymap, and every command's keys (ShortcutsEditor.h).
class ShortcutSettings : public juce::Component
{
public:
    ShortcutSettings (CommandBridge&, const ComputerKeyboard&, std::function<void (const juce::String& keymapName)> chooseKeymap);

    ShortcutsEditor& getEditor() noexcept { return editor; }
    juce::ComboBox& getKeymapBox() noexcept { return keymapBox; }

    void resized() override;

private:
    juce::Label keymapLabel;
    juce::ComboBox keymapBox;
    ShortcutsEditor editor;
};

//==============================================================================
// The Settings (above). It reads everything as it is made, which is as its card opens (MainWindow::showSettings(); it goes as
// the card closes), and again as what it shows tells of a change: a setting (Settings' listeners), the engine's devices and
// options, which its AudioIO tells of (overdub, the MIDI inputs, the recording correction, a buffer Low Latency changed...),
// and another project. Each marks it, and it reads everything once, at the next turn of the message loop, however many told
// meanwhile (a device chosen writes seven settings): what a click on a row changes shows in that row at once. The song's
// tracks and devices, for the delay and the track live MIDI plays, read those rows alone. A few times a second, at the
// displays' ticks, it looks only at what tells no one (pollWhatTellsNoOne()), and reads a row again only once that changed.
// A switch's row is greyed while its command can't run (Count-In without a song).
class SettingsPanel : public juce::Component,
                      private Settings::Listener,
                      private juce::ChangeListener,
                      private ProjectContext::Listener,
                      private juce::AsyncUpdater
{
public:
    using Group = SettingsGroup;
    static constexpr Group audio = Group::audio, midi = Group::midi, recording = Group::recording, appearance = Group::appearance,
                           help = Group::help, editing = Group::editing, files = Group::files, versions = Group::versions,
                           startup = Group::startup, updates = Group::updates, privacy = Group::privacy, models = Group::models,
                           assistant = Group::assistant, aiControl = Group::aiControl, shortcuts = Group::shortcuts;

    // What the window's owner does for it: another keymap (MainWindow::setKeymap()), and another interface size (its
    // setInterfaceScale()); without the second, there is no Interface Size row. The preferences that have a command (a
    // theme, Hover Help, Auto Save...) run it, so that the menus and the row show the same; a row of a command that isn't
    // registered isn't there. AI Control (services/AiControl.h), the app's, for the row that says how it stands, with Copy
    // Setup and New Token; without it, there is no such row. The model the AI Assistant talks to (services/ChatSetup.h), the
    // app's, for its group; without it, there is no such group. And the models Phazite can download for features of its own
    // (services/ModelStore.h), with what opens one's window (MainWindow::showModel()); without either, there is no Models group.
    struct Actions
    {
        std::function<void (const juce::String& keymapName)> chooseKeymap;
        std::function<void (float scale)> setInterfaceScale;
        AiControl* aiControl = nullptr;
        ChatSetup* chatSetup = nullptr;
        ModelStore* models = nullptr;
        std::function<void (const juce::String& modelID)> showModel {};
    };

    SettingsPanel (EngineContext&, CommandBridge&, ComputerKeyboard&, ProjectContext&, Settings&, Actions);
    ~SettingsPanel() override;

    // The list scrolled to a group's title, or the Shortcuts page.
    void showGroup (Group);
    bool showsShortcuts() const noexcept { return onShortcuts; }

    // Filters the list to the settings whose name, description or group have each word, the table of contents counting those
    // left in each group, the count at the field's end saying how many in all; with none, one line says so. "@modified" among
    // the words (Filter's Modified puts it there) keeps only the settings that differ from their defaults.
    void search (const juce::String& text);
    static constexpr const char* modifiedFilter = "@modified"; // not user text: the word VS Code's settings filter by

    // The search's end: its count ("3 Settings Found", or nothing while it doesn't search), Clear (enabled while there is
    // something to clear) and Filter, whose menu has Modified. Clear and Filter are one Tab stop after the search, as VS Code's
    // action bar is: Clear, or Filter while Clear is off; Left and Right go from one to the other, Enter and Space press.
    juce::TextEditor& getSearchField() noexcept { return searchField; }
    juce::String getCountText() const;
    juce::Button& getClearButton() noexcept { return clearButton; }
    juce::Button& getFilterButton() noexcept { return filterButton; }
    juce::PopupMenu getFilterMenu();

    // In the narrow layout alone, at the search's left (before it in Tab's order): Contents, whose menu lists what the table of
    // contents lists (the groups, with their counts while searching, and Shortcuts), the one shown ticked; an item goes there
    // as a click on its entry does.
    juce::Button& getContentsButton() noexcept { return contentsButton; }
    juce::PopupMenu getContentsMenu();

    juce::Viewport& getList() noexcept;
    juce::Component& getContents() noexcept;
    ShortcutSettings& getShortcuts() noexcept { return *shortcutPage; }

    // The table of contents' width as it shows, with the list's left side there (0 while it is hidden, narrower than both at
    // their least); and the sash between them, which a drag moves (each at least its least) and a double-click puts back at
    // SettingsTint::tocWidth. The settings keep its width (Settings::settingsContentsWidth).
    int getContentsWidth() const noexcept { return shownContentsWidth; }
    bool isNarrow() const noexcept { return shownContentsWidth == 0; }
    PanelDivider& getSash() noexcept { return sash; }

    // The groups the table of contents lists now (not Shortcuts), with the count of each while searching; the one marked
    // as the list scrolls (or Shortcuts); where a group's entry is, in the panel's coordinates.
    std::vector<Group> getListedGroups() const;
    int getCount (Group) const;
    std::optional<Group> getMarkedGroup() const;
    juce::Rectangle<int> getContentsEntry (Group) const;

    // A group's title's place in the list; a row by its name; the rows the list shows; whether "No Settings Found" shows.
    int getGroupTop (std::optional<Group>) const;
    SettingRow* findRow (const juce::String& title) const;
    juce::Array<SettingRow*> getShownRows() const;
    bool showsNoResults() const;

    // For tests: the delay's sentences, under the buffer's row; the Bluetooth warning, or nothing.
    juce::String getDelayText() const;
    juce::String getWarning() const;

    // For tests: how many times it has read the engine and the song for its rows (all of them, or one); and what its looks at
    // what tells no one have read: the keyboard layout from the system, the track live MIDI plays, the delay the engine
    // waits for with Low Latency's switch, and the devices' delays.
    int countReads() const noexcept { return reads; }

    struct Looks
    {
        int layouts = 0, liveTracks = 0, delays = 0, deviceDelays = 0;
    };

    const Looks& getLooks() const noexcept { return looks; }

    void paint (juce::Graphics&) override;
    void resized() override;
    std::unique_ptr<juce::ComponentTraverser> createKeyboardFocusTraverser() override; // the search first, as it opens

private:
    class Contents;
    class ListView;
    class GroupTitle;
    struct AudioRows;

    EngineContext& engine;
    CommandBridge& commands;
    ComputerKeyboard& computerKeyboard;
    ProjectContext& projectContext;
    Settings& settings;
    Actions actions;

    // Clear or Filter, which tells as the keys leave it (resetSearchStop()).
    struct SearchButton : public IconButton
    {
        using IconButton::IconButton;
        std::function<void()> onFocusLost;

        void focusLost (FocusChangeType cause) override
        {
            IconButton::focusLost (cause);

            if (onFocusLost != nullptr)
                onFocusLost();
        }
    };

    SearchField searchField;
    juce::Label countLabel, noResults;
    SearchButton clearButton, filterButton;
    IconButton contentsButton;
    PanelDivider sash;
    int contentsWidth = SettingsTint::tocWidth, shownContentsWidth = SettingsTint::tocWidth, widthAtDragStart = 0;
    std::unique_ptr<Contents> contents;
    std::unique_ptr<ListView> listView;
    std::unique_ptr<juce::Component> list; // the rows, under their groups' titles, which the list view scrolls
    std::unique_ptr<ShortcutSettings> shortcutPage;

    std::vector<Group> groups;
    juce::OwnedArray<GroupTitle> titles;
    std::vector<std::unique_ptr<SettingRow>> rows;
    std::unique_ptr<AudioRows> audioRows;
    juce::OwnedArray<juce::ToggleButton> midiSwitches; // made again as MIDI inputs come and go
    juce::StringArray shownMidiInputs;
    juce::StringArray searchWords; // without "@modified"
    bool searching = false, modifiedOnly = false;
    std::optional<Group> clickedGroup; // the last entry clicked, marked while the list can't scroll its title to the top
    juce::Component::SafePointer<SettingRow> focusedRow;
    bool onShortcuts = false;

    SettingRow& addRow (Group, const juce::String& title, const juce::String& description);

    // A preference that a command switches (and the menus tick): its row takes the command's name and description, as the
    // command palette and the shortcuts show them, runs the command, and puts the setting's default back. None where the
    // command isn't registered.
    void addSwitch (Group, const juce::String& commandID, const BoolSetting&);
    bool isCommandEnabled (const juce::String& commandID) const; // a switch's row is greyed while it isn't

    // The computer keyboard's switch, which runs its command ("input.computerKeyboard") as the others do, but with words of
    // its own: they name the keys the layout in use types, which the command's fixed sentence can't. None where the command
    // isn't registered.
    void addKeyboardSwitch();
    void addAudioRows();
    void addMidiRows();
    void addPreferenceRows();
    void addPrivacyRows();   // where its commands are registered (options.usageNumbers, options.sentUsageNumbers)
    void addAssistantRows(); // where there is a ChatSetup (AssistantSettings.h has their controls)
    struct ChatSetupWatch;   // hears it change, for its rows
    std::unique_ptr<ChatSetupWatch> chatSetupWatch;
    void askForModelsInView();
    void addAiControlRows(); // where its command is registered (options.aiControl)
    struct AiControlWatch;   // hears AI Control change, for its row
    std::unique_ptr<AiControlWatch> aiControlWatch;
    void addModelRows(); // a row a model, with its state, Show... and Remove
    struct ModelWatch;   // hears the models change, for their rows
    std::unique_ptr<ModelWatch> modelWatch;
    void updateAudio();
    bool updateDelay(); // the delay's sentences and the Bluetooth warning: whether they changed
    void updateMidi();
    void refreshAll();  // every row read again, now
    void refreshSoon(); // the same at the next turn of the message loop, once however often asked meanwhile
    void handleAsyncUpdate() override;

    // What tells no one, looked at about four times a second (every eighth tick of the displays' ticker: DisplayTicker.h), the
    // devices' delays at every third look (at least once a second), and each row read again only once what it shows changed:
    // as shown last, the delay the engine waits for and Low Latency's switch, the devices' delays, the layout's fingerprint
    // and the track live MIDI plays.
    std::unique_ptr<TickedLook> watch;
    static constexpr double looksPerSecond = 4.0;
    static constexpr int looksBetweenDeviceDelays = 3;
    int looksSinceDeviceDelays = 0;
    SettingRow *keysRow = nullptr, *liveMidiRow = nullptr; // the computer keyboard's, and live MIDI's
    SettingRow* noMidiRow = nullptr;                       // "No MIDI devices found", while there are none
    double polledDelay = 0.0;
    bool polledLowLatency = false;
    DelayCompensation shownCompensation;
    juce::uint32 polledLayout = 0;
    TrackID shownLiveTrack;
    int reads = 0;
    Looks looks;
    void pollWhatTellsNoOne();
    juce::String describeLiveMidi (TrackID) const;
    void layOutList();
    void placeSearchEnd();   // the count and the buttons inside the field's right end, its text stopping before them
    void resetSearchStop();  // Clear the Tab stop of the search's buttons while it is on, else Filter
    struct SearchButtonKeys; // the arrows and Space on Clear and Filter
    std::unique_ptr<SearchButtonKeys> searchButtonKeys;
    void markGroupInView();
    void rowFocused (SettingRow&); // the row focused last, scrolled into view
    void scrollRowIntoView (SettingRow&);
    void addFilter (const juce::String& filter);
    void setContentsWidth (int); // as the sash sets it

    void settingChanged (const juce::String& key) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the devices or the engine's options changed
    void projectChanged() override;
    void songChanged (const SongChanges&) override; // the delay's devices, and live MIDI's track

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsPanel)
};
} // namespace phazite::ui
