// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's settings: every key it keeps in its settings file (Phazite.settings in the user's application data:
// getFileOptions()), with its default and when a change is saved. Code reads and writes Phazite's settings only through
// this list.
#pragma once

#include "model/base/Song.h"
#include "player/project/Export.h"

#include <juce_data_structures/juce_data_structures.h>

#include <iterator>
#include <limits>
#include <span>
#include <string_view>

namespace phazite
{
// When a changed setting reaches the file.
enum class SaveTiming
{
    now, // saved at once
    soon // within 2 s (the file's timer) and on close: values that change during drags or with every placement
};

struct BoolSetting
{
    const char* key = "";
    bool defaultValue = false;
    SaveTiming save = SaveTiming::now;
};

// A number's least and greatest value; without them, any finite number. Settings::get() refuses a number outside (a
// settings file may be edited by hand or written by another build) and gives the default instead; Settings::set() takes one
// for a mistake in the code that sets it, asserts, and keeps the nearest number within.
struct NumberRange
{
    double least = std::numeric_limits<double>::lowest();
    double greatest = std::numeric_limits<double>::max();

    constexpr bool contains (double value) const noexcept { return value >= least && value <= greatest; }
};

struct NumberSetting
{
    const char* key = "";
    double defaultValue = 0.0;
    SaveTiming save = SaveTiming::now;
    NumberRange range {};
};

// A number whose default depends on where it is used, so each read gives it.
struct NumberSettingWithoutDefault
{
    const char* key = "";
    SaveTiming save = SaveTiming::now;
    NumberRange range {};
};

struct TextSetting
{
    const char* key = "";
    const char* defaultValue = "";
    SaveTiming save = SaveTiming::now;
};

// Text that is one of its words, which Phazite's code names: Settings::get() refuses any other (giving the default), and
// Settings::set() takes one for a mistake in the code that sets it, asserts, and keeps the default.
struct ChoiceSetting
{
    const char* key = "";
    const char* defaultValue = "";
    SaveTiming save = SaveTiming::now;
    std::span<const char* const> words {};

    constexpr bool allows (std::string_view word) const noexcept
    {
        for (const auto* each : words)
            if (word == each)
                return true;

        return false;
    }

    juce::StringArray getWords() const { return juce::StringArray (words.data(), (int) words.size()); }
};

// Lines of text, empty by default.
struct ListSetting
{
    const char* key = "";
    SaveTiming save = SaveTiming::now;
};

class Settings
{
public:
    // Every setting Phazite keeps, each by the key its file keeps it under, a number with its range and a choice with its
    // words. The theme, shown as the mode: one of Phazite's, or "system", as the operating system is set (app/MainWindow.cpp).
    // The look, what the window's surfaces are made of (ui::Look), in every mode but high contrast, which is Classic's alone:
    // Porcelain until one is chosen (the owner's choice).
    // The interface's size, from the least to the greatest the interface takes (ui/shell/SettingsPanel.h: interfaceScales).
    static constexpr const char* themeWords[] { "dark", "light", "highContrast", "system" };
    static constexpr ChoiceSetting theme { "phaziteTheme", "dark", SaveTiming::now, themeWords };
    static constexpr const char* lookWords[] { "classic", "porcelain", "slate" };
    static constexpr ChoiceSetting look { "phaziteLook", "porcelain", SaveTiming::now, lookWords };
    // Whether Phazite's windows wear the system's title bar on Linux, rather than Phazite's (ui::LookAndFeel::drawsTitleBars()): read as
    // Phazite starts.
    static constexpr BoolSetting systemTitleBars { "phaziteSystemTitleBars", false, SaveTiming::now };
    static constexpr BoolSetting startupSound { "phaziteStartupSound", true, SaveTiming::now }; // player/engine/StartupSound.h
    static constexpr BoolSetting hoverHelp { "phaziteHoverHelp", true, SaveTiming::now };
    static constexpr BoolSetting scrollContinuously { "phaziteScrollContinuously", false, SaveTiming::now }; // or turn pages
    // Whether the playlist shows what listeners wrote about the song on its share links, and Phazite looks for more by itself.
    static constexpr BoolSetting showListenerNotes { "phaziteShowListenerNotes", true, SaveTiming::now };

    // The name the user wrote under their last reply to one, with which the next begins: none until they write one.
    static constexpr TextSetting listenerReplyName { "phaziteListenerReplyName", "", SaveTiming::now };
    static constexpr BoolSetting computerKeyboard { "phaziteComputerKeyboard", false, SaveTiming::now }; // off at first (question 10)
    static constexpr NumberSetting interfaceScale { "phaziteInterfaceScale", 1.0, SaveTiming::now, { 0.75, 2.0 } };
    static constexpr BoolSetting welcomeShown { "phaziteWelcomeShown", false, SaveTiming::now };
    // The usage numbers (services/UsageNumbers.h): how far the question got whether they may be sent, and whether they are.
    static constexpr const char* usageNumbersQuestionWords[] { "notAsked", "asked", "answered" };
    static constexpr ChoiceSetting usageNumbersQuestion { "phaziteUsageNumbersQuestion", "notAsked", SaveTiming::now,
                                                          usageNumbersQuestionWords };
    static constexpr BoolSetting sendUsageNumbers { "phaziteSendUsageNumbers", false, SaveTiming::now };
    // not user text: its key, and the default keymap's name, by which Keymap::findBuiltIn() finds resources/keymaps/phazite.json
    static constexpr TextSetting keymap { "phaziteKeymap", "Phazite", SaveTiming::now };
    // not user text: the start of a keymap's changes' key, then the keymap's name; saved at once
    static constexpr const char* keyChangesPrefix = "phaziteKeyChanges.";
    static constexpr ListSetting recentProjects { "phaziteRecentProjects", SaveTiming::now };
    static constexpr ListSetting browserFolders { "phaziteBrowserFolders", SaveTiming::soon };
    // The browser's favorites, a line for each (services/Library.h: a file's size, the SHA-256 of its start and its path, or
    // a device's identifier); its collections, as JSON (each one's name, and its items' lines); and its recent items' keys.
    static constexpr ListSetting browserFavorites { "phaziteBrowserFavorites", SaveTiming::soon };
    static constexpr TextSetting browserCollections { "phaziteBrowserCollections", "", SaveTiming::soon };
    static constexpr ListSetting browserRecent { "phaziteBrowserRecent", SaveTiming::soon };
    static constexpr BoolSetting browserPreview { "phaziteBrowserPreview", true, SaveTiming::soon };
    // The preview's volume, a fader's position.
    static constexpr NumberSettingWithoutDefault browserPreviewVolume { "phaziteBrowserPreviewVolume", SaveTiming::soon, { 0.0, 1.0 } };
    static constexpr TextSetting browserOpenness { "phaziteBrowserOpenness", "", SaveTiming::soon };
    // Export's choices, within what it offers (player/project/Export.h): its formats, the least and greatest of its sample
    // rates, bit depths and an MP3's bit rates, and the ranges of its loudness targets (LUFS) and ceilings (dBTP).
    static constexpr const char* exportFormatWords[] { "wav", "flac", "mp3" };
    static constexpr ChoiceSetting exportFormat { "phaziteExportFormat", "wav", SaveTiming::now, exportFormatWords };
    static constexpr NumberSetting exportSampleRate { "phaziteExportSampleRate",
                                                      44100.0,
                                                      SaveTiming::now,
                                                      { exportSampleRates[0], exportSampleRates[std::size (exportSampleRates) - 1] } };
    static constexpr NumberSetting exportBitDepth { "phaziteExportBitDepth",
                                                    24.0,
                                                    SaveTiming::now,
                                                    { exportBitDepths[0], exportBitDepths[std::size (exportBitDepths) - 1] } };
    static constexpr NumberSetting exportBitRate { "phaziteExportBitRate",
                                                   320.0,
                                                   SaveTiming::now,
                                                   { exportBitRates[0], exportBitRates[std::size (exportBitRates) - 1] } };
    static constexpr BoolSetting exportNormalize { "phaziteExportNormalize", false, SaveTiming::now };
    static constexpr NumberSetting exportLoudnessTarget { "phaziteExportLoudnessTarget",
                                                          -14.0,
                                                          SaveTiming::now,
                                                          { minLoudnessTarget, maxLoudnessTarget } };
    static constexpr NumberSetting exportTruePeakCeiling { "phaziteExportTruePeakCeiling",
                                                           -1.0,
                                                           SaveTiming::now,
                                                           { minTruePeakCeiling, maxTruePeakCeiling } };
    static constexpr BoolSetting exportStems { "phaziteExportStems", false, SaveTiming::now }; // the song, or its stems
    // The loudness Check Mix holds a mix against (player/mixer/MixCheckModel.h: MixTarget), apart from Export's: a mix is
    // checked for one place while its export is made for another.
    static constexpr const char* mixCheckTargetWords[] { "streaming", "broadcast", "loud", "none" };
    static constexpr ChoiceSetting mixCheckTarget { "phaziteMixCheckTarget", "streaming", SaveTiming::now, mixCheckTargetWords };
    static constexpr ListSetting pluginsGettingAllKeys { "phazitePluginsGettingAllKeys", SaveTiming::now }; // plug-ins, by identity
    static constexpr ListSetting pluginsCrashedLoading { "phazitePluginsCrashedLoading", SaveTiming::now }; // kept off, by identity
    static constexpr TextSetting knownPlugins { "phaziteKnownPlugins", "", SaveTiming::soon };              // the scan's list, JUCE's XML
    // The audio device and MIDI inputs (player/engine/internal/AudioIO.h): JUCE's device manager's state, empty until a
    // first run chose one; the MIDI inputs switched off, by their IDs; the recordings' options (MIDI overdub and quantize, a
    // bar counted in before recording, and the song played from two bars before); and the correction of the inputs' delay for
    // recordings, in milliseconds, within 100 ms either way, saved soon: its field changes it at each step of a drag, and
    // nothing reads the file for it before Phazite opens again.
    static constexpr TextSetting audioSetup { "phaziteAudioSetup", "", SaveTiming::now };
    static constexpr ListSetting midiInputsOff { "phaziteMidiInputsOff", SaveTiming::now };
    static constexpr BoolSetting recordOverdub { "phaziteRecordOverdub", true, SaveTiming::now };
    static constexpr BoolSetting recordQuantize { "phaziteRecordQuantize", false, SaveTiming::now };
    static constexpr BoolSetting recordCountIn { "phaziteRecordCountIn", false, SaveTiming::now };
    static constexpr BoolSetting recordPreRoll { "phaziteRecordPreRoll", false, SaveTiming::now };
    static constexpr NumberSetting recordingCorrection { "phaziteRecordingCorrection", 0.0, SaveTiming::soon, { -100.0, 100.0 } };
    // Render Ahead, in the Audio group: the engine plays the tracks nobody plays ahead of the audio device (EngineContext.h:
    // setRenderAhead()), on unless it is turned off; the app's engine follows it (app/AppServices.h: followRenderAhead()).
    static constexpr BoolSetting renderAhead { "phaziteRenderAhead", true, SaveTiming::now };
    static constexpr BoolSetting guide { "phaziteGuide", true, SaveTiming::now };
    static constexpr ListSetting guideStepsDone { "phaziteGuideStepsDone", SaveTiming::now }; // the guide's steps, by name
    static constexpr ListSetting lessonsDone { "phaziteLessonsDone", SaveTiming::now };       // the lessons finished, by id
    // The main window's place and size while it isn't maximized, in the desktop's coordinates ("x y width height", as
    // juce::Rectangle writes it), and whether it is maximized (app/MainWindow.h: placeWindow()): where it opens next time,
    // if a screen there still exists. The first time, maximized, so that the device editors have the room of the whole
    // screen; un-maximized then, at its default size, centred on the main screen.
    static constexpr TextSetting windowPlace { "phaziteWindowPlace", "", SaveTiming::soon };
    static constexpr BoolSetting windowMaximized { "phaziteWindowMaximized", true, SaveTiming::soon };
    static constexpr TextSetting panelLayout { "phazitePanelLayout", "", SaveTiming::soon }; // ui/shell/PanelLayout.h
    static constexpr TextSetting viewPlaces { "phaziteViewPlaces", "", SaveTiming::soon };   // ui/shell/Panels.h: ViewPlaces
    // The playlist's track headers' width, in pixels (ui/playlist/Playlist.h).
    static constexpr NumberSetting playlistHeaderWidth { "phazitePlaylistHeaderWidth", 200.0, SaveTiming::soon, { 150.0, 360.0 } };
    // The piano roll's velocity lane: its height as dragged, and whether its chevron folds it (ui/pianoroll/PianoRoll.h). The
    // height, and the settings' table of contents' width below, take no range here: what they may be depends on the window,
    // which their views keep them within.
    static constexpr NumberSetting pianoRollVelocityHeight { "phazitePianoRollVelocityHeight", 72.0, SaveTiming::soon };
    static constexpr BoolSetting pianoRollVelocityFolded { "phazitePianoRollVelocityFolded", false, SaveTiming::soon };
    // The settings' table of contents' width, as its sash was dragged (ui/shell/SettingsPanel.h), in pixels: view state.
    static constexpr NumberSetting settingsContentsWidth { "phaziteSettingsContentsWidth", 200.0, SaveTiming::soon };

    // Bounce Each Version, in Save Version's menu (ui/versions/VersionsView.h); and Auto Save (File > Auto Save, as VS Code's: a
    // saved project saves itself a moment after each change, app/ProjectSession.h).
    static constexpr BoolSetting versionBounce { "phaziteVersionBounce", false, SaveTiming::now };
    // Show Automatic Saves, in the Versions view's menu: whether its history lists the automatic saves between the versions.
    static constexpr BoolSetting versionShowAutomatic { "phaziteVersionShowAutomatic", true, SaveTiming::now };
    static constexpr BoolSetting autoSave { "phaziteAutoSave", true, SaveTiming::now };

    // How many steps each project's undo history keeps (model/base/Song.h: setUndoSteps(), within the same range), for the
    // projects opened from then on (app/AppServices.h sets it as it changes; the Settings window's Editing group shows it).
    // The steps are kept whatever their size, as in the DAWs that count steps: a thousand large edits hold their memory until
    // they go. Saved soon: its field changes it at each step of a drag, and it takes effect at once without the file.
    static constexpr NumberSetting undoSteps { "phaziteUndoSteps",
                                               Song::defaultUndoSteps,
                                               SaveTiming::soon,
                                               { Song::minimumUndoSteps, Song::maximumUndoSteps } };

    // This computer, as projects' histories know it (model/versions/VersionsModel.h: setThisComputer()): an ID made the first
    // time Phazite runs, never a name.
    static constexpr TextSetting computer { "phaziteComputer", "", SaveTiming::now };

    // Whether Phazite asks its releases for a newer version each time it opens (services/Updates.h): off until the user turns
    // it on (docs/design.md, section 22).
    static constexpr BoolSetting updateCheck { "phaziteUpdateCheck", false, SaveTiming::now };

    // AI Control (services/AiControl.h): whether an AI app may reach Phazite through its MCP server on 127.0.0.1, off until
    // the user turns it on (docs/design/privacy-licences.md); the port it listens at, above the ports the system keeps, saved
    // at once (its field sets it once, on Return or as the keys leave it, since each new port moves the server and makes a
    // new token); and the tools it offers: the small set, for local models, or the full one (services/AiTools.h: AiToolSet).
    // Its token is in a file of its own, never here.
    static constexpr BoolSetting aiControl { "phaziteAiControl", false, SaveTiming::now };
    static constexpr NumberSetting aiControlPort { "phaziteAiControlPort", 4830.0, SaveTiming::now, { 1024.0, 65535.0 } };
    static constexpr const char* aiControlToolsWords[] { "small", "full" };
    static constexpr ChoiceSetting aiControlTools { "phaziteAiControlTools", "small", SaveTiming::now, aiControlToolsWords };

    // The Assistant's model (services/ChatSetup.h): whose it is, none until the user chooses one, and then nothing is sent
    // anywhere; its id, as its server lists it; and the address of a server that is none of those Phazite knows. Its key is in
    // the system's store of secrets, never here.
    static constexpr const char* assistantProviderWords[] { "none", "ollama", "lmStudio", "claude", "openAi", "gemini", "other" };
    static constexpr ChoiceSetting assistantProvider { "phaziteAssistantProvider", "none", SaveTiming::now, assistantProviderWords };
    static constexpr TextSetting assistantModel { "phaziteAssistantModel", "", SaveTiming::now };
    static constexpr TextSetting assistantAddress { "phaziteAssistantAddress", "", SaveTiming::now };

    // The models whose licence the user accepted, where one asks for more than Phazite's own does: a line for each, its ID and
    // its file's SHA-256, so that another version of it asks again (services/ModelStore.h).
    static constexpr ListSetting acceptedModels { "phaziteAcceptedModels", SaveTiming::now };

    // What Convert to MIDI's window asked last (services/AudioToMidi.h: AudioToMidiOptions): how readily it hears a note, in
    // percent, 50 being the model's own; the shortest note it keeps, in milliseconds; and whether it writes pitch bends, off at
    // first, as the model hears pitch in thirds of a semitone, which makes a steady note waver.
    static constexpr NumberSetting audioToMidiSensitivity { "phaziteAudioToMidiSensitivity", 50.0, SaveTiming::now, { 0.0, 100.0 } };
    static constexpr NumberSetting audioToMidiShortest { "phaziteAudioToMidiShortest", 128.0, SaveTiming::now, { 10.0, 1000.0 } };
    static constexpr BoolSetting audioToMidiBends { "phaziteAudioToMidiBends", false, SaveTiming::now };

    // The sound generator (services/SoundGenerator.h): how many sounds a set has, which its window's field sets (within
    // SoundSetRequest::mostSounds); and the seed of the next set made without one, counted on from the first run so that each
    // set is another, and no clock is asked.
    static constexpr NumberSetting soundsPerSet { "phaziteSoundsPerSet", 5.0, SaveTiming::soon, { 1.0, 24.0 } };
    static constexpr NumberSetting soundsNextSeed { "phaziteSoundsNextSeed", 1.0, SaveTiming::soon, { 1.0, 999999999.0 } };

    // Kept in that file (which must outlive this), or, without one, in memory (tests). The parameter isn't named
    // 'file': it would hide the member (C4458, -Wshadow).
    explicit Settings (juce::PropertiesFile* propertiesFile = nullptr);

    // Where Phazite keeps its settings, and the folder they are in, where it keeps what else it keeps of its own (whether
    // the last run closed properly).
    static juce::PropertiesFile::Options getFileOptions();
    static juce::File getFolder();

    // The folder for what stays on this computer, as it can be large or is of no use on another. On Windows it isn't that of
    // the settings, which go along to a network's other computers there.
    static juce::File getLocalFolder();

    bool get (const BoolSetting&) const;
    double get (const NumberSetting&) const;                                    // within its range, or its default
    double get (const NumberSettingWithoutDefault&, double defaultValue) const; // within its range, or the default given
    juce::String get (const TextSetting&) const;
    juce::String get (const ChoiceSetting&) const;    // one of its words, or its default
    juce::StringArray get (const ListSetting&) const; // without empty lines

    void set (const BoolSetting&, bool);
    void set (const NumberSetting&, double); // within its range
    void set (const NumberSettingWithoutDefault&, double);
    void set (const TextSetting&, const juce::String&);
    void set (const ChoiceSetting&, const juce::String&);    // one of its words
    void set (const ListSetting&, const juce::StringArray&); // stored as lines

    // The user's changes to a keymap's keys, as XML (the UI's KeymapStore writes them), saved at once.
    juce::String getKeyChanges (const juce::String& keymapName) const;
    void setKeyChanges (const juce::String& keymapName, const juce::String& xml);

    // Writes what has changed to the file now, the changes waiting to be saved soon included. Nothing in memory.
    void saveNow();

    // Hears each setting that changed, by its key (a keymap's changes by keyChangesPrefix and the keymap's name), right after
    // it is kept: what shows a setting in two places (a menu's tick and the Settings window's row) shows it the same. A
    // setting set to what it holds already tells no one. Message thread.
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void settingChanged (const juce::String& key) = 0;
    };

    void addListener (Listener*);
    void removeListener (Listener*);

private:
    std::unique_ptr<juce::PropertySet> inMemory;
    juce::PropertySet* storage = nullptr;
    juce::PropertiesFile* file = nullptr;
    juce::ListenerList<Listener> listeners;

    double readNumber (const char* key, const NumberRange&, double defaultValue) const; // within the range, or the default

    // Kept, saved as its timing says, and the listeners told, if it changed.
    void store (const juce::String& key, const juce::var& value, SaveTiming);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Settings)
};
} // namespace phazite
