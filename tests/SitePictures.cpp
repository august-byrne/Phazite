// SPDX-License-Identifier: AGPL-3.0-or-later
// The website's pictures of Phazite, for the home page of the phazite-site repository, which keeps them (its
// src/pictures/: docs/design/decisions.md says why they aren't kept here): the window as the app builds it
// (AppScreen.h), in its look, painted without a screen at three times its size, for the page to zoom into, each with an
// example song: the whole window as the README shows it (ReadmePicture.cpp), the playlist, the piano roll with chords and
// with drums, the mixer while the song plays, and each of Phazite's own devices as an example song sets it (or with a
// preset of its own, for those the songs don't use). Each is painted in the dark theme and in the light one ("-light"),
// as the site has both, in the app's default look (Porcelain), or in the one PHAZITE_SITE_PICTURES_LOOK names (classic,
// porcelain or slate). ctest and CI skip them; after a change to how the window looks, run them from a build in the
// repository with
//   phazite_tests.exe --test-suite=site-pictures --no-skip
// with the environment variable PHAZITE_SITE_PICTURES naming the folder for them, the site's src/pictures. The home
// page's captions point at places in these pictures (phazite-site: src/pages/index.astro), so look at the page after
// painting them anew, and commit both there together.
#include "AppScreen.h"
#include "GoldenFiles.h"
#include "RealTimePlayback.h"
#include "TestCaptures.h"
#include "app/MainWindow.h"
#include "devices/core/Clock.h"
#include "devices/dsp/MultimodeFilter.h"
#include "devices/filter/FilterEffect.h"
#include "devices/sampler/Sampler.h"
#include "player/engine/EngineContext.h"
#include "services/Library.h"
#include "services/Settings.h"
#include "song/arrangement/AudioClipModel.h"
#include "song/arrangement/PlaylistModel.h"
#include "song/arrangement/TimelineModel.h"
#include "song/commands/internal/Undo.h"
#include "song/devices/internal/AmpSound.h"
#include "song/mixer/MixerModel.h"
#include "song/modulation/ModulationModel.h"
#include "song/notes/NotesModel.h"
#include "song/presets/PresetModel.h"
#include "song/project/internal/ProjectContext.h"
#include "ui/browser/Browser.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceWindowContent.h"
#include "ui/devices/FmEditor.h"
#include "ui/devices/ModulatorEditor.h"
#include "ui/devices/MultibandEditor.h"
#include "ui/devices/ParameterControls.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/Inspector.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/playlist/Playlist.h"
#include "ui/shell/Panels.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <optional>
#include <vector>

namespace
{
using namespace phazite::test;

// The main window's menus as its title bar shows them: their names only.
struct MenuNames : juce::MenuBarModel
{
    juce::StringArray getMenuBarNames() override { return phazite::getMainMenuNames(); }
    juce::PopupMenu getMenuForIndex (int, const juce::String&) override { return {}; }
    void menuItemSelected (int, int) override {}
};

juce::File getRepository()
{
    return getGoldenFolder().getParentDirectory().getParentDirectory();
}

// A theme the website shows, and what its pictures' names end with.
struct Theme
{
    phazite::ui::ThemeName name;
    const char* ending;
};

const Theme themes[] = { { phazite::ui::ThemeName::dark, "" }, { phazite::ui::ThemeName::light, "-light" } };

// What the app has next to it and the tests have not, for as long as it lives: the look with Inter from the source tree,
// and a copy of Phazite's presets next to the test program, where the app looks for them as it makes an example song.
struct Look
{
    Look()
    {
        REQUIRE (lookAndFeel.hasInter());
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        presets.deleteRecursively();
        REQUIRE (getFactoryPresetsFolder().copyDirectoryTo (presets));
    }

    ~Look()
    {
        presets.deleteRecursively();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    // The theme of the windows made from now on, and of their pictures' names: in the look PHAZITE_SITE_PICTURES_LOOK names
    // (classic, porcelain or slate; where it names none, the app's default, Settings::look's), so that the pictures of one
    // look can be painted beside another's and compared.
    void show (const Theme& theme)
    {
        lookAndFeel.setTheme (phazite::ui::getThemeFor (getLookToPaint(), phazite::ui::getMode (theme.name)));
        ending = theme.ending;
    }

    static phazite::ui::Look getLookToPaint()
    {
        const auto word = juce::SystemStats::getEnvironmentVariable ("PHAZITE_SITE_PICTURES_LOOK", phazite::Settings::look.defaultValue);
        const auto look = word == "porcelain" ? phazite::ui::Look::porcelain
                          : word == "slate"   ? phazite::ui::Look::slate
                                              : phazite::ui::Look::classic;
        REQUIRE_MESSAGE ((look != phazite::ui::Look::classic || word == "classic"),
                         "PHAZITE_SITE_PICTURES_LOOK names classic, porcelain or slate");
        return look;
    }

    const juce::File presets = phazite::Library::getDefaultFactoryPresetsFolder();
    phazite::ui::LookAndFeel lookAndFeel { getRepository().getChildFile ("resources/fonts/Inter") };
    juce::String ending;
};

// The window with an example song, as the main window shows it on Windows with an audio output open.
struct Stage
{
    Stage (const Look& lookToUse, const char* song, int height = 800)
        : look (lookToUse)
    {
        screen.window.setSize (1280, height);
        auto& titleBar = screen.shell.getTitleBar();
        titleBar.setMenus (&menus);
        titleBar.setWindowActions (phazite::ui::TitleBar::WindowActions { [] {}, [] {}, [] {}, [] { return false; } });

        // The song, opened from Help as a new project, with the renders of its clips that follow the tempo made.
        screen.session.openAtStartup();
        dispatchPendingMessages();
        REQUIRE (screen.registry.invoke ("help.example." + juce::String (song)));
        dispatchPendingMessages();
        REQUIRE (dispatchMessagesUntil ([this] { return phazite::getClipRenderProgress (context()).renders == 0; }, 60000));
    }

    phazite::ProjectContext& context() { return screen.session.getContext(); }

    phazite::TrackID track (const char* name)
    {
        for (const auto id : phazite::getAllPlaylistTracks (context()))
            if (phazite::getTrackRow (context(), id)->name == juce::String (name))
                return id;

        FAIL ("the song has no track named " << name);
        return {};
    }

    void run (const char* command)
    {
        INFO (command);
        REQUIRE (screen.registry.invoke (command));
        dispatchPendingMessages();
    }

    template <typename View>
    bool shows()
    {
        dispatchPendingMessages();
        auto* view = findAll<View> (screen.shell).getFirst();
        return view != nullptr && view->isShowing();
    }

    phazite::ui::Playlist& playlist()
    {
        auto* found = findAll<phazite::ui::Playlist> (screen.shell).getFirst();
        REQUIRE (found != nullptr);
        return *found;
    }

    // A track's clip that starts at a beat, in the piano roll with the window to itself, the playhead at its start: opened
    // once the editor fills the window, as a clip opens zoomed to the size the editor has, its notes in the middle of it.
    // Then so many pixels further down.
    void showInPianoRoll (const char* trackName, double startBeats, int pixelsDown = 0)
    {
        auto& selection = context().getSongSelection();
        const auto start = phazite::BeatPosition::fromBeats (startBeats);
        selection.clear();
        screen.showView<phazite::ui::PianoRoll> ("view.pianoRoll");
        run ("view.maximizeEditor");
        phazite::movePlayhead (context(), start);

        for (const auto& clip : phazite::getClips (context(), track (trackName)))
            if (clip.range.getStart() == start)
                selection.add (clip.id);

        REQUIRE (selection.getClips().size() == 1);
        dispatchPendingMessages();
        auto* pianoRoll = findAll<phazite::ui::PianoRoll> (screen.shell).getFirst();
        REQUIRE (pianoRoll != nullptr);
        pianoRoll->setScrollY (pianoRoll->getScrollY() + pixelsDown);
    }

    // The playlist from its first track, wherever it went for the track the song opened with selected.
    void showFirstTrack()
    {
        auto& view = playlist();
        Mouse mouse (view);

        for (int notch = 0; notch < 10; ++notch)
            mouse.wheel ({ view.getWidth() / 2, view.getHeight() - 30 }, 1.0f);
    }

    // A part of the window, or all of it, into <name>.png (<name>-light.png in the light theme) in the pictures' folder, at
    // so many times its size: with the pointer out of the window, the status bar as with an open output, and what the
    // display's frames move where it is now.
    void write (const juce::String& name, juce::Component* part = nullptr, float scale = 3.0f)
    {
        const juce::File folder (juce::SystemStats::getEnvironmentVariable ("PHAZITE_SITE_PICTURES", {}));
        REQUIRE_MESSAGE (folder.isDirectory(), "set PHAZITE_SITE_PICTURES to the folder for the pictures, phazite-site's src/pictures");
        writeTo (folder.getChildFile (name + look.ending + ".png"), part != nullptr ? *part : static_cast<juce::Component&> (screen.window),
                 scale);
    }

    // The same into a file, of a component in the window or of another window's, or of a part of it.
    void writeTo (const juce::File& file, juce::Component& painted, float scale, std::optional<juce::Rectangle<int>> part = std::nullopt)
    {
        Mouse (screen.window).moveTo ({ -100, -100 });
        phazite::EngineContext::AudioOutput output;
        output.isOpen = true;
        output.type = "Windows Audio";
        output.name = "Speakers";
        output.sampleRate = 48000.0;
        output.bufferSamples = 480;
        output.bufferSeconds = output.latencySeconds = 0.01;
        screen.shell.getStatusBar().showAudioOutput (output);
        screen.shell.getHintBar().setAlert ({}, nullptr);
        settle (300);
        screen.window.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0);

        const auto picture = painted.createComponentSnapshot (part.value_or (painted.getLocalBounds()), true, scale);
        file.deleteFile();
        juce::FileOutputStream stream (file);
        REQUIRE (stream.openedOk());
        REQUIRE (juce::PNGImageFormat().writeImageToStream (picture, stream));
        const auto wrote =
            "Wrote " + file.getFullPathName() + " (" + juce::String (picture.getWidth()) + " x " + juce::String (picture.getHeight()) + ")";
        MESSAGE (wrote.toStdString());
    }

    // A device's editor, as the Devices view shows it in the lower panel: from the chain column's line rightwards, its header
    // in the panel's tab row over it (no panel's tabs, no column), so that the picture is about the device.
    void writeDevice (const juce::String& typeName, phazite::DeviceID device)
    {
        auto& area = getViewAreaOf (screen.showInDevicesView (device));
        const juce::File folder (juce::SystemStats::getEnvironmentVariable ("PHAZITE_SITE_PICTURES", {}));
        REQUIRE_MESSAGE (folder.isDirectory(), "set PHAZITE_SITE_PICTURES to the folder for the pictures, phazite-site's src/pictures");
        const auto line = area.getColumnLine();
        REQUIRE_FALSE (line.isEmpty());
        writeTo (folder.getChildFile ("device-" + typeName.toLowerCase().replaceCharacter (' ', '-') + look.ending + ".png"), area, 2.0f,
                 area.getLocalBounds().withLeft (line.getX()));
    }

    // The lower panel's area that shows the Devices view: its tabs, the column, the line, the header row and the editor.
    static phazite::ui::ViewArea& getViewAreaOf (juce::Component& view)
    {
        auto* area = view.findParentComponentOfClass<phazite::ui::ViewArea>();
        REQUIRE (area != nullptr);
        return *area;
    }

    const Look& look;
    MenuNames menus;
    AppScreen screen;
};

// A capture and a cabinet put on an Amp, which comes with neither, as they are its user's: files made here, the capture's
// saying of itself what those that people share say.
void loadAmpFiles (Stage& stage, phazite::DeviceID amp)
{
    auto& song = *phazite::findSong (stage.context());
    const auto& folder = stage.screen.temp.folder;
    const auto capture = folder.getChildFile ("British Crunch.nam");
    REQUIRE (capture.replaceWithText (
        makeLinearText ("48000", R"({ "name": "Gain at 6", "gear_make": "Valve", "gear_model": "Combo 30 W", "tone_type": "crunch" })")));
    REQUIRE (phazite::setCaptureFile (song, amp, capture));
    REQUIRE (phazite::setCabinetFile (song, amp, writeSound (folder.getChildFile ("Closed Back 4x12.wav"), 0.2)));
    dispatchPendingMessages();
}
} // namespace

// As the README's picture (ReadmePicture.cpp), which the app's own presets make a little different: the devices as the
// song sets them.
TEST_CASE ("The website's picture of the window" * doctest::test_suite ("site-pictures") * doctest::skip())
{
    Look look;

    for (const auto& theme : themes)
    {
        look.show (theme);
        Stage stage (look, "houseGroove");
        auto& context = stage.context();

        // More of the tracks in view: the drums' folder collapsed, and every track a step shorter.
        context.getSongSelection().selectOnly (stage.track ("Drums"));
        dispatchPendingMessages();
        stage.run ("track.collapse");
        context.getSongSelection().clear();
        dispatchPendingMessages();
        stage.run ("track.shorter");

        // The organ's clip selected and its devices in the lower panel, whose filter the lane under it automates.
        context.getSongSelection().selectOnly (phazite::getClips (context, stage.track ("Organ")).front().id);

        if (stage.shows<phazite::ui::Inspector>())
            stage.run ("view.toggleInspector");

        stage.screen.showView<phazite::ui::DevicesView> ("view.devices");

        // The browser's instruments open, and Sounds, which offers Phazite Sounds' download, closed.
        auto* browser = findAll<phazite::ui::Browser> (stage.screen.shell).getFirst();
        REQUIRE (browser != nullptr);
        REQUIRE (browser->getTree().getRootItem() != nullptr);
        auto& places = *browser->getTree().getRootItem();

        for (int i = 0; i < places.getNumSubItems(); ++i)
        {
            auto& place = *places.getSubItem (i);

            if (place.getUniqueName().contains (":Instruments:"))
                place.setOpen (true);
            else if (place.getUniqueName().contains (":Sounds:"))
                place.setOpen (false);
        }

        // The playhead in the second drop, and the whole song in the playlist from its first track.
        phazite::movePlayhead (context, phazite::BeatPosition::fromBeats (232.0));
        settle (300);
        stage.playlist().zoomToFit();
        stage.showFirstTrack();
        stage.write ("window", nullptr, 2.0f);
    }
}

TEST_CASE ("The website's picture of the playlist" * doctest::test_suite ("site-pictures") * doctest::skip())
{
    Look look;

    for (const auto& theme : themes)
    {
        look.show (theme);
        Stage stage (look, "houseGroove");
        stage.run ("view.maximizeSong");

        // The playhead past the song's end, out of the picture: the page draws one of its own, which its scroll moves.
        phazite::movePlayhead (stage.context(), phazite::BeatPosition::fromBeats (400.0));
        dispatchPendingMessages();
        stage.playlist().zoomToFit();
        stage.showFirstTrack();
        stage.write ("playlist");
    }
}

TEST_CASE ("The website's pictures of the piano roll" * doctest::test_suite ("site-pictures") * doctest::skip())
{
    Look look;

    for (const auto& theme : themes)
    {
        look.show (theme);

        // The keys in the middle of the song, with every other track's notes over and under them: four rows further down, for
        // the bass and the drums.
        {
            Stage stage (look, "loFiBeat");
            stage.showInPianoRoll ("Keys", 64.0, 4 * 14);
            stage.write ("piano-roll");
        }

        // The drop's first four bars of drums, a clip.
        {
            Stage stage (look, "houseGroove");
            stage.showInPianoRoll ("Beat", 128.0);
            stage.write ("piano-roll-drums");
        }
    }
}

TEST_CASE ("The website's picture of the mixer, while the song plays" * doctest::test_suite ("site-pictures") * doctest::skip())
{
    Look look;

    for (const auto& theme : themes)
    {
        look.show (theme);
        Stage stage (look, "houseGroove", 700);

        // As wide as the window before the mixer shows, and the selection told of: it then goes along its strips only as far as
        // the selected track's needs, which is not at all, and the picture starts at the drums' bus and the tracks in it.
        stage.context().getSongSelection().selectOnly (stage.track ("Organ"));
        dispatchPendingMessages();
        stage.run ("view.maximizeSong");
        stage.run ("view.mixer");
        phazite::movePlayhead (stage.context(), phazite::BeatPosition::fromBeats (128.0)); // the drop

        RealTimePlayback playback;
        stage.run ("transport.playStop");
        REQUIRE (playback.waitForBlocks (700)); // long enough for the loudness meter's short-term reading
        stage.write ("mixer");
        stage.run ("transport.playStop");
    }
}

TEST_CASE ("The website's pictures of Phazite's devices" * doctest::test_suite ("site-pictures") * doctest::skip())
{
    Look look;

    for (const auto& theme : themes)
    {
        look.show (theme);
        juce::StringArray painted;

        // Each as the first example song that has it sets it.
        for (const auto* song : { "houseGroove", "loFiBeat", "exodus" })
        {
            Stage stage (look, song);
            juce::StringArray own;

            for (const auto& type : phazite::getDeviceTypes (stage.context()))
                if (type.isBuiltIn)
                    own.add (type.name);

            auto tracks = phazite::getMixerChannels (stage.context());
            tracks.push_back ({}); // the master

            for (const auto track : tracks)
            {
                auto devices = phazite::getEffects (stage.context(), track);

                if (const auto instrument = phazite::getInstrument (stage.context(), track))
                    devices.push_back (*instrument);

                for (const auto& device : devices)
                {
                    if (device.isContainer || ! own.contains (device.name) || painted.contains (device.name))
                        continue;

                    stage.context().getSongSelection().selectOnly (track);
                    stage.writeDevice (device.name, device.id);
                    painted.add (device.name);
                }
            }
        }

        // The others on a track of their own, each with the first of its presets, or as it starts where it has none (the
        // Tuner, which has nothing to keep), and the Amp with files of its own.
        Stage stage (look, "houseGroove");
        const auto types = phazite::getDeviceTypes (stage.context());
        const auto devices = stage.screen.addEveryOwnDevice();
        size_t next = 0;

        for (const auto& type : types)
        {
            if (! type.isBuiltIn)
                continue;

            const auto device = devices[next++];

            if (painted.contains (type.name))
                continue;

            auto presets = getFactoryPresetsFolder().getChildFile (type.name).findChildFiles (
                juce::File::findFiles, true, juce::String ("*") + phazite::presetExtension);
            presets.sort();
            INFO (type.name);

            if (! presets.isEmpty())
                REQUIRE (phazite::loadPresetInto (stage.context(), device, presets.getFirst()));

            if (type.name == "Amp")
                loadAmpFiles (stage, device);

            dispatchPendingMessages();
            stage.writeDevice (type.name, device);
            painted.add (type.name);
        }

        MESSAGE (("Painted " + painted.joinIntoString (", ")).toStdString());
    }
}

//==============================================================================
// Every view of Phazite's own devices, for reviews of their design rather than for the site: each device's editor in each of
// its modes, its Main and More, pages and tabs, and in the states its own choices and groups show (the sampler's modes, the
// FM synth's views and another operator selected, the multiband's bands, the Filter's types), as an example song plays through
// it (the Vocoder, a voice: addVoice()), in the Devices view with the window at three sizes and at a third of the default
// dock's width, and in a window of its own; and each kind of modulator's editor, as its chip pops it out. In the dark theme, or the light where PHAZITE_DEVICE_PICTURES_MODE
// says light, in the look PHAZITE_SITE_PICTURES_LOOK names. Run them from a build in the repository with
//   phazite_tests.exe --test-suite=device-pictures --no-skip
// with PHAZITE_DEVICE_PICTURES naming the folder for them (a folder for each device, its pictures numbered, and views.txt
// saying what each shows), and PHAZITE_DEVICE_PICTURES_ONLY, where set, the devices to paint by name, separated by commas
// ("EQ,Synth"; "Modulators" for the modulators' editors).
namespace
{
juce::File getDevicePicturesFolder()
{
    const juce::File folder (juce::SystemStats::getEnvironmentVariable ("PHAZITE_DEVICE_PICTURES", {}));
    REQUIRE_MESSAGE (folder.isDirectory(), "set PHAZITE_DEVICE_PICTURES to the folder for the pictures");
    return folder;
}

bool isWanted (const juce::String& name)
{
    const auto only =
        juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PHAZITE_DEVICE_PICTURES_ONLY", {}), ",", {});

    if (only.isEmpty())
        return true;

    for (const auto& wanted : only)
        if (wanted.trim().equalsIgnoreCase (name))
            return true;

    return false;
}

// What a device shows beyond its modes, pages and tabs: a choice of its own set, a group of its own shown. Each sets it in
// the editor and says what it set.
using Shown = std::function<juce::String (phazite::ui::DeviceEditorBase&)>;

Shown showChoice (phazite::devices::DeviceParameter parameter, int option)
{
    return [parameter, option] (phazite::ui::DeviceEditorBase& editor)
    {
        auto handle = phazite::ui::getParameterOf (editor.getDevice(), parameter);
        handle.setValue ((float) option);
        return handle.getName() + " " + handle.getText ((float) option);
    };
}

std::vector<Shown> getStatesOf (const juce::String& typeName)
{
    std::vector<Shown> states;

    if (typeName == "Sampler")
        for (int mode = 0; mode < 4; ++mode)
            states.push_back (showChoice (phazite::devices::Sampler::mode, mode));
    else if (typeName == "Filter")
        for (int type = 0; type < (int) std::size (phazite::devices::dsp::filterModeIDs); ++type)
            states.push_back (showChoice (phazite::devices::FilterEffect::filterType, type));
    else if (typeName == "FM")
    {
        for (int view = 0; view < 3; ++view)
            states.push_back (
                [view] (phazite::ui::DeviceEditorBase& editor)
                {
                    editor.showView (view);
                    return "view " + editor.getViewName (view);
                });

        // The Operators view with another operator selected, which a modulator.
        states.push_back (
            [] (phazite::ui::DeviceEditorBase& editor)
            {
                auto& fm = dynamic_cast<phazite::ui::FmEditor&> (editor);
                editor.showView (0);
                fm.selectOperator (1);
                return juce::String ("operator 2 selected");
            });
    }
    else if (typeName == "Synth")
        for (int view = 0; view < 3; ++view)
            states.push_back (
                [view] (phazite::ui::DeviceEditorBase& editor)
                {
                    editor.showView (view);
                    return "view " + editor.getViewName (view);
                });
    else if (typeName == "Multiband")
        for (int band = 0; band < 4; ++band)
            states.push_back (
                [band] (phazite::ui::DeviceEditorBase& editor)
                {
                    auto& multiband = dynamic_cast<phazite::ui::MultibandEditor&> (editor);
                    multiband.selectBand (band);
                    return "band " + multiband.getBandButton (band).getButtonText();
                });

    if (states.empty())
        states.push_back ([] (phazite::ui::DeviceEditorBase&) { return juce::String(); });

    return states;
}

// A device's pictures, numbered, in its folder, and what each shows, in views.txt there.
struct ViewPictures
{
    ViewPictures (Stage& s, const juce::File& f)
        : stage (s),
          folder (f)
    {
        folder.deleteRecursively();
        REQUIRE (folder.createDirectory());
    }

    ~ViewPictures() { folder.getChildFile ("views.txt").replaceWithText (lines.joinIntoString ("\n") + "\n"); }

    void write (juce::Component& painted, const juce::String& what)
    {
        const auto file = folder.getChildFile (juce::String (++count).paddedLeft ('0', 3) + ".png");
        stage.writeTo (file, painted, 1.0f);
        lines.add (file.getFileName() + "  " + what + "  (" + juce::String (painted.getWidth()) + " x " + juce::String (painted.getHeight())
                   + ")");
    }

    // An editor in every view it has: each of its modes, in each the states given, each of the mode's views (its Main, then
    // its More, or the device's own views) that didn't show beside one painted already, each page, and each of its columns'
    // tabs, the first of each column's together, then the second, and so on. An editor not on the shared frame, as it shows.
    void writeEveryView (const juce::String& where, juce::Component& painted, phazite::ui::DeviceEditorBase* editor,
                         const std::vector<Shown>& states)
    {
        if (editor == nullptr)
        {
            write (painted, where);
            return;
        }

        for (int mode = 0; mode < editor->getNumLayouts(); ++mode)
        {
            juce::StringArray said { where };

            if (auto* modes = editor->getModeTabs())
            {
                modes->getTab (mode).triggerClick();
                dispatchPendingMessages();
                said.add ("mode " + modes->getTab (mode).getButtonText());
            }

            for (const auto& state : states)
            {
                auto stateSaid = said;
                stateSaid.add (state (*editor));
                dispatchPendingMessages();
                const auto shownFirst = editor->getShownView();
                std::vector<int> viewsPainted;

                for (int view = 0; view < editor->getNumViews(); ++view)
                {
                    if ((editor->getModeTabs() != nullptr && editor->getViewMode (view) != mode)
                        || std::find (viewsPainted.begin(), viewsPainted.end(), view) != viewsPainted.end())
                        continue;

                    editor->showView (view);

                    if (editor->getShownView() != view)
                        continue;

                    for (int each = 0; each < editor->getNumViews(); ++each)
                        if (editor->isViewShown (each))
                            viewsPainted.push_back (each);

                    auto viewSaid = stateSaid;

                    if (editor->areViewsSideBySide())
                        viewSaid.add ("views side by side");
                    else if (editor->isMoreView (view))
                        viewSaid.add ("More");
                    else if (editor->getViewName (view).isNotEmpty())
                        viewSaid.add ("view " + editor->getViewName (view));

                    writeView (painted, *editor, viewSaid);
                }

                editor->showView (shownFirst);
            }
        }
    }

    // The view an editor shows, on each of its pages, and in each its columns' tabs.
    void writeView (juce::Component& painted, phazite::ui::DeviceEditorBase& editor, const juce::StringArray& viewSaid)
    {
        auto& layout = editor.getLayout();

        for (int page = 0; page < std::max (1, layout.getNumPages()); ++page)
        {
            auto pageSaid = viewSaid;

            if (layout.usesPages())
            {
                layout.showPage (page);
                pageSaid.add ("page " + juce::String (page + 1) + " of " + juce::String (layout.getNumPages()) + ": "
                              + layout.getPageName (page));
            }

            // The columns under tabs on the page shown.
            const auto showsTabs = [&layout] (int column)
            {
                const auto* tab = layout.usesTabs (column) ? layout.getPartTab (column, 0) : nullptr;
                return tab != nullptr && tab->isShowing();
            };

            int depth = 1;

            for (int column = 0; column < layout.getNumColumns(); ++column)
                if (showsTabs (column))
                    depth = std::max (depth, layout.getNumParts (column));

            for (int tab = 0; tab < depth; ++tab)
            {
                auto tabSaid = pageSaid;

                for (int column = 0; column < layout.getNumColumns(); ++column)
                {
                    if (! showsTabs (column))
                        continue;

                    const auto part = std::min (tab, layout.getNumParts (column) - 1);
                    layout.showPart (column, part);
                    tabSaid.add ("tab " + layout.getPartName (column, part));
                }

                tabSaid.removeEmptyStrings();
                write (painted, tabSaid.joinIntoString (", "));
            }
        }
    }

    Stage& stage;
    const juce::File folder;
    juce::StringArray lines;
    int count = 0;
};

phazite::ui::DeviceEditorBase* findEditorIn (juce::Component& shown)
{
    if (auto* editor = dynamic_cast<phazite::ui::DeviceEditorBase*> (&shown))
        return editor;

    return findAll<phazite::ui::DeviceEditorBase> (shown).getFirst();
}

// A device as a song plays through it, from a beat: in the Devices view at each window size, then in a window of its own.
void writeDeviceViews (Stage& stage, const juce::String& typeName, phazite::DeviceID device, phazite::TrackID track, double beat)
{
    INFO (typeName);
    ViewPictures pictures (stage, getDevicePicturesFolder().getChildFile (typeName.toLowerCase().replaceCharacter (' ', '-')));
    const auto states = getStatesOf (typeName);

    stage.context().getSongSelection().selectOnly (track);
    dispatchPendingMessages();
    phazite::movePlayhead (stage.context(), phazite::BeatPosition::fromBeats (beat));
    RealTimePlayback playback;
    stage.run ("transport.playStop");
    REQUIRE (playback.waitForBlocks (400));

    for (const auto& size : { juce::Point<int> { 1280, 800 }, juce::Point<int> { 1920, 1080 }, juce::Point<int> { 2560, 1440 } })
    {
        stage.screen.window.setSize (size.x, size.y);
        dispatchPendingMessages();
        auto& view = stage.screen.showInDevicesView (device);
        REQUIRE (view.getShownBody() != nullptr);
        auto& body = *view.getShownBody();
        pictures.writeEveryView ("window " + juce::String (size.x) + " x " + juce::String (size.y), Stage::getViewAreaOf (view),
                                 findEditorIn (body), states);
    }

    stage.screen.window.setSize (1280, 800);
    dispatchPendingMessages();

    // At a third of the default dock's width (a Windows-snapped half of a small screen gives about that), as tall: an editor of
    // its own in a window that size.
    {
        auto editor = phazite::ui::createDeviceEditor (stage.context(), device);
        REQUIRE (editor != nullptr);
        TestWindow window (*editor, 552 / 3, 272);
        dispatchPendingMessages();
        pictures.writeEveryView ("a third of the dock", *editor, findEditorIn (*editor), states);
    }

    {
        phazite::ui::DeviceWindowContent content (stage.context(), device);
        TestWindow window (content, content.getWidth(), content.getHeight());
        dispatchPendingMessages();
        REQUIRE (content.getEditor() != nullptr);
        pictures.writeEveryView ("own window", content, findEditorIn (*content.getEditor()), states);
    }

    stage.run ("transport.playStop");
}

// A voice for the Vocoder to hear, on a track of its own: a buzz (the Synth's saw) through its Vowel filter, whose three
// formants stand as a sung vowel's do, singing a line of held notes from a beat on. The same each time: nothing random. The
// example songs have no voice, and a vocoder on their chords lights only at their stabs.
phazite::TrackID addVoice (Stage& stage, double beat)
{
    auto& context = stage.context();
    const auto track = phazite::addTrackAtEnd (context, false);
    const auto types = phazite::getDeviceTypes (context);
    const auto synth = std::find_if (types.begin(), types.end(), [] (const auto& type) { return type.isBuiltIn && type.name == "Synth"; });
    REQUIRE (synth != types.end());
    phazite::chooseInstrument (context, track, *synth);
    dispatchPendingMessages();
    const auto instrument = phazite::getInstrument (context, track);
    REQUIRE (instrument.has_value());
    auto device = phazite::getDeviceHandle (context, instrument->id);
    auto filterType = device.getParameter ("filterType");
    filterType.setValue ((float) phazite::devices::dsp::FilterMode::vowel);
    auto cutoff = device.getParameter ("cutoff");
    cutoff.setValue (1200.0f); // "ah"
    const auto clip = phazite::addMidiClipAt (context, track, phazite::BeatPosition::fromBeats (beat - 4.0));
    REQUIRE (clip.isValid());

    {
        phazite::UndoStep step (*phazite::findSong (context), "Voice");
        const int line[] = { 52, 55, 57, 55, 52, 50, 52, 55 };

        for (int note = 0; note < 32; ++note)
            phazite::addNote (context, clip, line[note % 8], phazite::BeatPosition::fromBeats (beat - 4.0 + note * 2.0),
                              phazite::BeatDuration::fromBeats (1.9), 100);
    }

    dispatchPendingMessages();
    return track;
}

// Where a track plays: a beat into its first clip; a track without clips (a bus, a reverb's, the master) at the song's 17th
// bar.
double getBeatWhereItPlays (Stage& stage, phazite::TrackID track)
{
    const auto clips =
        track.isValid() ? phazite::getClips (stage.context(), track) : decltype (phazite::getClips (stage.context(), track)) {};
    return clips.empty() ? 64.0 : clips.front().range.getStart().inBeats() + 1.0;
}
} // namespace

TEST_CASE ("Pictures of every view of Phazite's devices, as a song plays through them" * doctest::test_suite ("device-pictures")
           * doctest::skip())
{
    Look look;
    look.show (themes[juce::SystemStats::getEnvironmentVariable ("PHAZITE_DEVICE_PICTURES_MODE", {}) == "light" ? 1 : 0]);
    juce::StringArray painted;

    // Each as the first example song that has it sets it, playing where its track plays.
    for (const auto* song : { "houseGroove", "loFiBeat", "exodus" })
    {
        Stage stage (look, song);
        juce::StringArray own;

        for (const auto& type : phazite::getDeviceTypes (stage.context()))
            if (type.isBuiltIn)
                own.add (type.name);

        auto tracks = phazite::getMixerChannels (stage.context());
        tracks.push_back ({}); // the master

        for (const auto track : tracks)
        {
            auto devices = phazite::getEffects (stage.context(), track);

            if (const auto instrument = phazite::getInstrument (stage.context(), track))
                devices.push_back (*instrument);

            for (const auto& device : devices)
            {
                if (device.isContainer || ! own.contains (device.name) || painted.contains (device.name))
                    continue;

                painted.add (device.name);

                if (isWanted (device.name))
                    writeDeviceViews (stage, device.name, device.id, track, getBeatWhereItPlays (stage, track));
            }
        }
    }

    // The others after the effects of a track that plays, each with the first of its presets, or as it starts where it has
    // none (the Tuner, which has nothing to keep), and the Amp with files of its own.
    {
        Stage stage (look, "houseGroove");
        const auto track = stage.track ("Organ");

        for (const auto& type : phazite::getDeviceTypes (stage.context()))
        {
            if (! type.isBuiltIn || type.isInstrument || painted.contains (type.name))
                continue;

            painted.add (type.name);

            if (! isWanted (type.name))
                continue;

            const auto on = type.name == "Vocoder" ? addVoice (stage, 64.0) : track;
            phazite::addEffect (stage.context(), on, type);
            dispatchPendingMessages();
            const auto device = phazite::getEffects (stage.context(), on).back().id;
            auto presets = getFactoryPresetsFolder().getChildFile (type.name).findChildFiles (
                juce::File::findFiles, true, juce::String ("*") + phazite::presetExtension);
            presets.sort();

            if (! presets.isEmpty())
                REQUIRE (phazite::loadPresetInto (stage.context(), device, presets.getFirst()));

            if (type.name == "Amp")
                loadAmpFiles (stage, device);

            dispatchPendingMessages();
            writeDeviceViews (stage, type.name, device, on, 64.0);
        }
    }

    // Each kind of modulator's editor, on a track that plays, as its chip pops it out.
    if (isWanted ("Modulators"))
    {
        Stage stage (look, "houseGroove");
        const auto track = stage.track ("Organ");
        ViewPictures pictures (stage, getDevicePicturesFolder().getChildFile ("modulators"));
        phazite::movePlayhead (stage.context(), phazite::BeatPosition::fromBeats (64.0));
        RealTimePlayback playback;
        stage.run ("transport.playStop");
        REQUIRE (playback.waitForBlocks (200));

        for (const auto type : phazite::allModulatorTypes)
        {
            const auto modulator = phazite::addModulator (stage.context(), track, type);
            REQUIRE (modulator.isValid());
            dispatchPendingMessages();
            phazite::ui::ModulatorEditor editor (stage.context(), modulator);

            // On the call-out's ground, as the window shows it (its glass set aside: nothing is behind it here).
            struct OnCallOut : juce::Component
            {
                explicit OnCallOut (juce::Component& shown)
                {
                    addAndMakeVisible (shown);
                    setSize (shown.getWidth(), shown.getHeight());
                }

                void paint (juce::Graphics& g) override { g.fillAll (phazite::ui::getPalette (*this).surfaceRaised); }
            } onCallOut (editor);

            TestWindow window (onCallOut, onCallOut.getWidth(), onCallOut.getHeight());
            REQUIRE (playback.waitForBlocks (100));
            pictures.write (onCallOut, phazite::getModulator (stage.context(), modulator)->name);
        }

        stage.run ("transport.playStop");
    }

    MESSAGE (("Painted " + painted.joinIntoString (", ")).toStdString());
}
