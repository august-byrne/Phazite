// SPDX-License-Identifier: AGPL-3.0-or-later
// Every button in the window says what it is for (ui::ButtonIntent), or that it is a tab or a choice's option
// (ui::ButtonRole): the looks draw a button's key by its intent (ui/theme/Materials.h). The walk (ButtonIntentWalk.h) goes
// through the window as it opens, each view in turn over a song with something of everything, each of the inspector's
// pages, the pack's card, and every device editor in the Devices view, each of its page and part tabs in turn. What the
// window holds hidden is walked too (the transport's tempo-stretch panel). The cards, the dialogs and the panels made apart
// are walked by their own tests: the settings card, the welcome window, About, New Project, the command palette, Clean Up,
// the notices, the shortcuts editor, the export window, the progress panel, the progressions panel, the sound generator,
// the plug-in picker, the Updates window, a device notice and the lesson card (SettingsModalTests.cpp, WelcomeTests.cpp...
// LessonsTests.cpp).
#include "AppScreen.h"
#include "ButtonIntentWalk.h"
#include "InstrumentFiles.h"
#include "RepresentativeSong.h"
#include "SandboxedPlugins.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "UiTestHelpers.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/SongSelection.h"
#include "model/automation/AutomationModel.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/NotesModel.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/InstrumentLoads.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/browser/Browser.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/Inspector.h"
#include "ui/mixer/MixCheckView.h"
#include "ui/mixer/MixerView.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/playlist/Playlist.h"
#include "ui/project/ProjectView.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/versions/VersionsView.h"

#include <PhaziteText/app.h>

#include <algorithm>
#include <optional>
#include <vector>

namespace
{
// The tabs inside a component (a device editor's pages and parts, a band's), shown or not.
std::vector<juce::Component::SafePointer<juce::Button>> findTabs (juce::Component& c)
{
    std::vector<juce::Component::SafePointer<juce::Button>> tabs;

    for (auto* button : phazite::test::findAll<juce::Button> (c))
        if (phazite::ui::getButtonRole (*button) == phazite::ui::ButtonRole::tab)
            tabs.emplace_back (button);

    return tabs;
}
} // namespace

TEST_CASE ("Every button in the window says what it is for, or that it is a tab, in every view and every device editor's page")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    const phazite::test::TestPlugin testPlugin;
    const phazite::test::SandboxedPlugins sandboxedPlugins;
    phazite::test::AppScreen screen;
    REQUIRE (screen.registry.add (
        { .id = "options.settings", .name = phazite::text::app::commands::options::settings::name, .perform = [] {} }));
    screen.shell.refreshShortcutTexts();
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();

    // The window empty, as it opens, before the song.
    phazite::test::checkButtonIntents (screen.shell, "the window, as it opens");

    phazite::test::addRepresentativeSong (*screen.session.getProject(), context, screen.temp.folder.getChildFile ("Sounds"));
    auto devices = screen.addEveryOwnDevice();

    // And a sampler playing an SFZ instrument, loaded: its editor's Instrument mode.
    const auto grand = phazite::test::writeGrand (screen.temp.folder.getChildFile ("Instruments"));
    const auto instrumentSampler = phazite::addInstrumentTrack (context, grand, {});
    REQUIRE (instrumentSampler.isValid());
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            return phazite::getInstrumentInfo (phazite::makeDeviceHandle (*phazite::findSong (context), instrumentSampler)).state
                   == phazite::InstrumentInfo::State::loaded;
        }));
    devices.push_back (instrumentSampler);
    phazite::test::dispatchPendingMessages();

    std::optional<phazite::ClipID> notes, audio;

    for (const auto track : phazite::getAllPlaylistTracks (context))
        for (const auto& clip : phazite::getClips (context, track))
            (clip.kind == phazite::ClipType::audio ? audio : notes) = clip.id;

    REQUIRE (notes.has_value());
    REQUIRE (audio.has_value());

    const auto walk = [] (juce::Component& view, const juce::String& what) { phazite::test::checkButtonIntents (view, what); };

    walk (screen.shell, "the window");
    walk (screen.showView<phazite::ui::Playlist> ("view.playlist"), "playlist");
    walk (screen.showView<phazite::ui::MixerView> ("view.mixer"), "mixer");
    context.getSongSelection().selectOnly (*notes);
    walk (screen.showView<phazite::ui::PianoRoll> ("view.pianoRoll"), "piano roll");
    context.getSongSelection().selectOnly (*audio);
    walk (screen.showView<phazite::ui::AudioClipEditor> ("view.pianoRoll"), "audio clip editor");
    auto& inspector = screen.showView<phazite::ui::Inspector> ("view.toggleInspector");
    walk (inspector, "inspector, an audio clip");

    // Each of the inspector's other pages, made for what is selected: a track (its instrument, effects, sends, output and
    // colour), notes, automation points, a section, and the song with nothing selected (its key).
    {
        auto& selection = context.getSongSelection();
        // The page of the kind each selection asks for (its title), walked.
        const auto inspect = [&] (const char* kind, const juce::String& what)
        {
            phazite::test::dispatchPendingMessages();
            CHECK (inspector.getShown() == juce::String (kind));
            walk (inspector, "inspector, " + what);
        };

        const auto track = phazite::getAllPlaylistTracks (context).front();
        selection.selectOnly (track);
        inspect ("Track", "a track");

        const auto note = phazite::addNote (context, *notes, 60, phazite::BeatPosition(), phazite::BeatDuration::fromBeats (1.0), 100);
        selection.setNoteClips ({ *notes });
        selection.selectNotes ({ note });
        inspect ("Note", "notes");

        const auto volume = phazite::getVolume (context, track).getRef();
        const auto point = phazite::addAutomationPoint (context, volume, { phazite::BeatPosition(), 0.5f });
        selection.selectAutomationPoints (volume, { point });
        inspect ("Automation", "automation points");

        selection.clear(); // automation points stay selected through another selection's, and their page before a section's
        const auto boundaries = phazite::getSectionBoundaries (context); // after the sections the song has
        const auto after = boundaries.empty() ? phazite::BeatPosition() : *std::max_element (boundaries.begin(), boundaries.end());
        const auto section = phazite::addSectionAt (context, after);
        REQUIRE (section.isValid());
        selection.selectOnly (section);
        inspect ("Section", "a section");

        selection.clear();
        inspect ("Song", "the song");
    }

    walk (screen.showView<phazite::ui::Browser> ("view.browser"), "browser");
    walk (screen.showView<phazite::ui::ProjectView> ("view.project"), "project");
    walk (screen.showView<phazite::ui::VersionsView> ("view.versions"), "source control");
    walk (screen.showView<phazite::ui::AssistantView> ("view.assistant"), "the AI Assistant");
    walk (screen.showView<phazite::ui::MixCheckView> ("view.mixCheck"), "mix check");

    // Every device's editor, and each of its tabs in turn (a page, a part, a band), which can make what it shows.
    for (const auto device : devices)
    {
        const auto name = "Devices view, " + phazite::getDeviceName (*phazite::findSong (context), device);
        auto& view = screen.showInDevicesView (device);
        walk (view, name);

        for (const auto& shown : findTabs (view))
        {
            if (shown == nullptr || ! shown->isShowing() || ! shown->isEnabled())
                continue;

            const auto tabName = shown->getTitle().isNotEmpty() ? shown->getTitle() : shown->getButtonText();
            shown->triggerClick();
            phazite::test::dispatchPendingMessages();
            walk (view, name + ", its tab " + tabName);
        }
    }

    // The card that offers a preset's sound pack.
    if (auto* piano = screen.services.soundPacks.find ("Phazite Grand Piano"); piano != nullptr && ! piano->isInstalled())
    {
        REQUIRE (screen.shell.offerPack ("Phazite Grand Piano", "Grand Piano", {}));
        REQUIRE (screen.shell.getModal() != nullptr);
        walk (*screen.shell.getModal(), "the pack's card");
        screen.shell.closeModal();
    }
}
