// SPDX-License-Identifier: AGPL-3.0-or-later
// Pictures of the on/off switch (ui/components/PowerSwitch.h: the power symbol on a key) in every place it shows, to check by
// eye that its key clashes with nothing round it: a track's header with its arm beside it, a mixer strip's name row, the
// inspector's row, the Devices view's slots, the mixer's slots, a container's chains, a device's parts' title rows, a
// modulator's title row, and a sheet of the switch's states, in each look and mode, at 100 % and 200 %. ctest skips them; run
//   phazite_tests.exe --test-suite=switch-pictures --no-skip
// with the environment variable PHAZITE_SWITCH_PICTURES naming the folder for them: each place a folder of its own, each
// picture <look>-<mode>-<1x|2x>.png, and manifest.txt saying what each shows.
#include "AppScreen.h"
#include "GoldenFiles.h"
#include "UiTestHelpers.h"
#include "devices/fm/FmSynth.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/MixerModel.h"
#include "model/modulation/ModulationModel.h"
#include "model/notes/NotesModel.h"
#include "ui/components/ArmButton.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/TrackSwitch.h"
#include "ui/devices/DrumSamplerEditor.h"
#include "ui/devices/EqEditor.h"
#include "ui/devices/FmEditor.h"
#include "ui/devices/ModulatorEditor.h"
#include "ui/devices/MultibandEditor.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/ContainerEditor.h"
#include "ui/mixer/DeviceSlots.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/Inspector.h"
#include "ui/mixer/MixerView.h"
#include "ui/playlist/Playlist.h"
#include "ui/playlist/TrackHeader.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <vector>

namespace
{
using namespace phazite::test;

struct LookToPaint
{
    phazite::ui::Look look;
    const char* name;
};

const LookToPaint looks[] = { { phazite::ui::Look::classic, "classic" },
                              { phazite::ui::Look::porcelain, "porcelain" },
                              { phazite::ui::Look::slate, "slate" } };

struct ModeToPaint
{
    phazite::ui::ThemeMode mode;
    const char* name;
};

const ModeToPaint modes[] = { { phazite::ui::ThemeMode::dark, "dark" }, { phazite::ui::ThemeMode::light, "light" } };

constexpr int margin = 8; // around each place, in its own pixels

juce::File getPicturesFolder()
{
    const juce::File folder (juce::SystemStats::getEnvironmentVariable ("PHAZITE_SWITCH_PICTURES", {}));
    REQUIRE_MESSAGE (folder.isDirectory(), "set PHAZITE_SWITCH_PICTURES to a folder for the pictures");
    return folder;
}

void writePicture (const juce::File& file, const juce::Image& picture)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::FileOutputStream stream (file);
    REQUIRE (stream.openedOk());
    REQUIRE (juce::PNGImageFormat().writeImageToStream (picture, stream));
}

// Pictures joined one after another (under each other, or beside), on a background, in memory a window doesn't own.
juce::Image join (const std::vector<juce::Image>& pictures, juce::Colour background, bool beside = false)
{
    int width = 0, height = 0;

    for (const auto& picture : pictures)
    {
        width = beside ? width + picture.getWidth() : std::max (width, picture.getWidth());
        height = beside ? std::max (height, picture.getHeight()) : height + picture.getHeight();
    }

    juce::Image joined (juce::Image::ARGB, width, height, true, juce::SoftwareImageType());

    {
        juce::Graphics g (joined);
        g.fillAll (background);
        int at = 0;

        for (const auto& picture : pictures)
        {
            g.drawImageAt (picture, beside ? at : 0, beside ? 0 : at);
            at += beside ? picture.getWidth() : picture.getHeight();
        }
    }

    return joined;
}

// An area of a window's components, in the window's coordinates, with a margin, inside the window.
juce::Rectangle<int> getAreaOf (juce::Component& window, std::initializer_list<juce::Component*> parts)
{
    juce::Rectangle<int> area;

    for (auto* part : parts)
        if (part != nullptr)
            area = area.isEmpty() ? window.getLocalArea (part, part->getLocalBounds())
                                  : area.getUnion (window.getLocalArea (part, part->getLocalBounds()));

    return area.expanded (margin).getIntersection (window.getLocalBounds());
}

// A power switch shown in one state: under the pointer, held down, as the sheet shows it.
struct ShownSwitch : phazite::ui::PowerSwitch
{
    bool over = false, down = false;

    void paint (juce::Graphics& g) override { paintButton (g, over, down); }
};

// A track's switch shown in one state, as TrackSwitch draws it, and the arm beside it, armed or not.
struct ShownTrackSwitch : juce::Component
{
    phazite::MuteSolo state;
    bool over = false, down = false;
    phazite::ui::TintedIcon symbol { phazite::ui::Icon::power };

    void paint (juce::Graphics& g) override { phazite::ui::paintMuteSoloLight (g, *this, symbol, state, over, down); }
};

struct ShownArm : juce::Component
{
    bool armed = false;

    void paint (juce::Graphics& g) override { phazite::ui::paintArmLamp (g, *this, armed, false, false, std::nullopt); }
};

// The states sheet: a device's switch off and on as large as a track's (trackHitSize) and as a device part's title row has it
// (DeviceLayout::titleHeight), then a track's switch in each of its states with the arm beside it (armed in the first row,
// off in the rest), each at rest, under the pointer, held down, with the keyboard's focus and disabled (a track's: no disabled
// state shows).
struct StatesSheet : juce::Component
{
    static constexpr int labelWidth = 170, column = 76, row = 40;
    // not user text in the block below: the sheet's labels, for the pictures alone
    static constexpr const char* columns[] = { "at rest", "under the pointer", "pressed", "focused", "disabled" };

    struct PowerRow
    {
        const char* name;
        bool on;
        int size;
    };

    struct TrackRow
    {
        const char* name;
        phazite::MuteSolo state;
        bool armed;
    };

    // not user text in the block below: the sheet's labels, for the pictures alone
    static constexpr PowerRow powerRows[] = { { "device off (24 px)", false, phazite::ui::SwitchTint::trackHitSize },
                                              { "device on (24 px)", true, phazite::ui::SwitchTint::trackHitSize },
                                              { "part off (18 px row)", false, 18 },
                                              { "part on (18 px row)", true, 18 } };
    static constexpr TrackRow trackRows[] = { { "track playing, armed", {}, true },
                                              { "track muted", { .muted = true }, false },
                                              { "track soloed", { .soloed = true }, false },
                                              { "muted and soloed", { .muted = true, .soloed = true }, false },
                                              { "silenced by a solo", { .silencedBySolo = true }, false } };

    StatesSheet()
    {
        int y = row; // under the columns' names

        for (const auto& powerRow : powerRows)
        {
            for (int c = 0; c < 5; ++c)
            {
                auto& made = *switches.emplace_back (std::make_unique<ShownSwitch>());
                made.setToggleState (powerRow.on, juce::dontSendNotification);
                made.over = c == 1;
                made.down = c == 2;

                if (c == 3)
                    phazite::ui::setShownFocused (made);

                made.setEnabled (c != 4);
                made.setBounds (labelWidth + c * column + (column - powerRow.size) / 2, y + (row - powerRow.size) / 2, powerRow.size,
                                powerRow.size);
                addAndMakeVisible (made);
            }

            y += row;
        }

        constexpr auto size = phazite::ui::SwitchTint::trackHitSize;

        for (const auto& trackRow : trackRows)
        {
            for (int c = 0; c < 4; ++c)
            {
                // The switch with its arm to its left, as a track's header has them.
                const auto right = labelWidth + c * column + (column + 2 * size + phazite::ui::Space::xs) / 2;
                auto& made = *tracks.emplace_back (std::make_unique<ShownTrackSwitch>());
                made.state = trackRow.state;
                made.over = c == 1;
                made.down = c == 2;

                if (c == 3)
                    phazite::ui::setShownFocused (made);

                made.setBounds (right - size, y + (row - size) / 2, size, size);
                addAndMakeVisible (made);
                auto& arm = *arms.emplace_back (std::make_unique<ShownArm>());
                arm.armed = trackRow.armed;
                arm.setBounds (right - 2 * size - phazite::ui::Space::xs, y + (row - size) / 2, size, size);
                addAndMakeVisible (arm);
            }

            y += row;
        }

        setSize (labelWidth + 5 * column, y);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = phazite::ui::getPalette (*this);
        g.fillAll (p.surface);
        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (phazite::ui::TextSize::small));

        for (int c = 0; c < 5; ++c)
            g.drawFittedText (columns[c], labelWidth + c * column, 0, column, row, juce::Justification::centred, 2);

        int y = row;

        for (const auto& powerRow : powerRows)
        {
            g.drawText (powerRow.name, phazite::ui::Space::s, y, labelWidth, row, juce::Justification::centredLeft);
            y += row;
        }

        for (const auto& trackRow : trackRows)
        {
            g.drawText (trackRow.name, phazite::ui::Space::s, y, labelWidth, row, juce::Justification::centredLeft);
            y += row;
        }
    }

    std::vector<std::unique_ptr<ShownSwitch>> switches;
    std::vector<std::unique_ptr<ShownTrackSwitch>> tracks;
    std::vector<std::unique_ptr<ShownArm>> arms;
};

// The modulators' editors, one on and one off, side by side.
struct Modulators : juce::Component
{
    Modulators (phazite::ProjectContext& context, phazite::ModulatorID on, phazite::ModulatorID off)
        : first (context, on),
          second (context, off)
    {
        addAndMakeVisible (first);
        addAndMakeVisible (second);
        second.setTopLeftPosition (first.getRight(), 0);
        setSize (second.getRight(), std::max (first.getHeight(), second.getHeight()));
    }

    void paint (juce::Graphics& g) override { g.fillAll (phazite::ui::getPalette (*this).surfaceRaised); }

    phazite::ui::ModulatorEditor first, second;
};

phazite::DeviceID addDevice (phazite::Song& song, phazite::TrackID track, const juce::String& name, phazite::ProjectContext& context)
{
    for (const auto& type : phazite::getDeviceTypes (context))
    {
        if (type.isBuiltIn && type.name == name)
        {
            const auto device = phazite::addDeviceTo (song, track, type, nullptr);
            REQUIRE (device.isValid());
            return device;
        }
    }

    FAIL ("no device named " << name);
    return {};
}

phazite::TrackID addNamedTrack (phazite::Song& song, const juce::String& name)
{
    const auto track = phazite::addTrackAtEnd (song, false, nullptr);
    REQUIRE (track.isValid());
    phazite::setTrackName (song, track, name);
    return track;
}

phazite::DeviceID findLast (const std::vector<phazite::DeviceSlot>& slots)
{
    REQUIRE (! slots.empty());
    return slots.back().id;
}

juce::Array<phazite::ui::PowerSwitch*> findSwitches (juce::Component& in)
{
    return findAll<phazite::ui::PowerSwitch> (in);
}
} // namespace

TEST_CASE ("Pictures of the on/off switch in every place it shows" * doctest::test_suite ("switch-pictures") * doctest::skip())
{
    const auto folder = getPicturesFolder();
    phazite::ui::LookAndFeel lookAndFeel { getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile (
        "resources/fonts/Inter") };
    REQUIRE (lookAndFeel.hasInter());
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    AppScreen screen;
    screen.window.setSize (1920, 1080);
    screen.session.openAtStartup();
    dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);

    // not user text in the block below: the song's names and the manifest, for the pictures alone
    // Four tracks with a Synth each, the first with an effect on and one off; a fifth with the Stereo, its Bass part off; a
    // sixth with an EQ and a Compressor grouped into a container, the Compressor off.
    const auto lead = addNamedTrack (song, "Lead");
    const auto synth = addDevice (song, lead, "Synth", context);
    const auto delay = addDevice (song, lead, "Delay", context);
    const auto reverb = addDevice (song, lead, "Reverb", context);
    std::vector<phazite::TrackID> tracks { lead };

    for (const auto* name : { "Bass", "Keys", "Pad" })
    {
        tracks.push_back (addNamedTrack (song, name));
        addDevice (song, tracks.back(), "Synth", context);
    }

    const auto wide = addNamedTrack (song, "Wide");
    const auto stereo = addDevice (song, wide, "Stereo", context);
    // Lead's effects a column of seven, the Reverb off; Age's five parts all on, as it starts; twelve more tracks with a Synth
    // each, all playing but one, so that a column of sixteen lit keys shows with the one out.
    for (const auto* name : { "Filter", "Saturator", "Motion", "Limiter" })
        addDevice (song, lead, name, context);

    const auto aged = addNamedTrack (song, "Aged");
    const auto age = addDevice (song, aged, "Age", context);
    std::vector<phazite::TrackID> column (tracks);

    for (int i = 0; i < 12; ++i)
    {
        column.push_back (addNamedTrack (song, "Track " + juce::String (i + 6)));
        addDevice (song, column.back(), "Synth", context);
    }

    const auto bus = addNamedTrack (song, "Glue");
    const auto eq = addDevice (song, bus, "EQ", context);
    const auto compressor = addDevice (song, bus, "Compressor", context);
    // A track with the FM, for its operators' rows.
    const auto keysFm = addNamedTrack (song, "Keys FM");
    const auto fm = addDevice (song, keysFm, "FM", context);
    // Tracks with an EQ, a Drum Sampler and a Multiband, for the keys of an EQ's band, a drum pad and a Multiband's band.
    const auto tone = addNamedTrack (song, "Tone");
    const auto toneEq = addDevice (song, tone, "EQ", context);
    const auto drums = addNamedTrack (song, "Drums");
    const auto drumSampler = addDevice (song, drums, "Drum Sampler", context);
    const auto bands = addNamedTrack (song, "Bands");
    const auto multiband = addDevice (song, bands, "Multiband", context);
    // A clip on Lead with two notes, for the inspector's key of a clip and of notes.
    const auto clip = phazite::addMidiClipAt (context, lead, phazite::BeatPosition());
    const auto c4 = phazite::addNote (context, clip, 60, phazite::BeatPosition(), phazite::BeatDuration::fromBeats (1.0), 100);
    const auto e4 =
        phazite::addNote (context, clip, 64, phazite::BeatPosition::fromBeats (1.0), phazite::BeatDuration::fromBeats (1.0), 100);
    dispatchPendingMessages();
    phazite::setDeviceOn (context, reverb, false);
    phazite::setDeviceOn (context, compressor, false);
    const auto container = phazite::groupIntoContainer (context, { eq, compressor });
    REQUIRE (container.isValid());

    // Two of the lead's LFOs, the second off.
    const auto lfoOn = phazite::addModulator (context, lead, phazite::ModulatorType::lfo);
    const auto lfoOff = phazite::addModulator (context, lead, phazite::ModulatorType::lfo);
    phazite::setModulatorOn (context, lfoOff, false);
    context.getSongSelection().selectOnly (lead);
    dispatchPendingMessages();

    Modulators modulators (context, lfoOn, lfoOff);
    TestWindow modulatorWindow (modulators, modulators.getWidth(), modulators.getHeight());
    StatesSheet sheet;
    TestWindow sheetWindow (sheet, sheet.getWidth(), sheet.getHeight());

    juce::StringArray manifest;
    manifest.add ("Pictures of the on/off switch (the power symbol on a key) in every place it shows, painted by");
    manifest.add ("phazite_tests --test-suite=switch-pictures --no-skip (tests/SwitchPictures.cpp).");
    manifest.add ("Each picture is <place>/<look>-<mode>-<1x|2x>.png.");
    manifest.add ({});
    manifest.add ("Places:");
    manifest.add (
        "  tracks: the playlist's track headers, each with its arm beside its switch (Lead selected). Top half: Lead, Keys and Pad");
    manifest.add ("    playing, Bass muted. Bottom half: Keys soloed, so Lead and Pad are silenced by the solo, and Bass is muted.");
    manifest.add (
        "  column: every track's header in the playlist (Lead selected): all playing but Track 10, muted, so that the one key out");
    manifest.add ("    shows among the lit ones.");
    manifest.add ("  age: the Age's editor, its five parts on, as it starts.");
    manifest.add ("  strips: the mixer strips' name rows (Lead selected), in the same two states as the tracks.");
    manifest.add ("  inspector: the inspector's Mute and solo row for Lead, playing, then muted.");
    manifest.add ("  devices-view: the Devices view's column: the Synth (an instrument, no switch), the Delay on, the Reverb off and four");
    manifest.add ("    more effects on.");
    manifest.add (
        "  mixer-slots: the Lead track's mixer strip's device slots: the Delay, the Reverb off, the Filter, Saturator, Motion and");
    manifest.add ("    Limiter.");
    manifest.add ("  container: a container's chain beside the Devices view's column: the chain's switch for mute and solo, its EQ on");
    manifest.add ("    and its Compressor off.");
    manifest.add (
        "  synth-sound: the Synth's editor in the Devices view, its oscillators and filter switched on (each part's switch at its");
    manifest.add ("    title's right), all its Sound page's parts on one page at this window's size (1920 x 1080).");
    manifest.add (
        "  part-off: the Stereo's editor round its Bass part, switched off (its controls faint), the parts beside it without switches.");
    manifest.add ("  fm-operators: the FM's editor's Overview, its four operators' rows, each with its switch at its head's end, all on.");
    manifest.add ("  modulator: two LFOs' editors' title rows side by side, the first on, the second off.");
    manifest.add ("  eq-band: the EQ's editor, its selected band's row with its key at its title's end (Band 3, on), then Band 3 off: its");
    manifest.add ("    tab, dot, name and controls faint.");
    manifest.add ("  drum-pad-key: the Drum Sampler's editor, the selected pad's (36) key for mute and solo at its name row's end:");
    manifest.add ("    playing, muted, then soloed.");
    manifest.add ("  multiband-band-key: the Multiband's editor, each band's key for mute and solo at its head's end: all playing,");
    manifest.add ("    then Mid muted and High soloed (so Low and Mid are silenced by the solo).");
    manifest.add ("  inspector-clip: the inspector with a MIDI clip selected, its Plays key in the title: playing, then muted.");
    manifest.add ("  inspector-notes: the inspector with two notes selected, its Plays key in the title: playing, then muted.");
    manifest.add (
        "  states: a device's switch off and on, as large as a track's (24 px) and in a part's title row (18 px), at rest, under the");
    manifest.add (
        "    pointer, pressed, focused and disabled; then a track's switch (with its arm beside it, armed in the first row) playing,");
    manifest.add ("    muted, soloed, muted and soloed, and silenced by a solo, in the same states.");
    manifest.add ({});
    manifest.add ("Looks: classic, porcelain, slate. Modes: dark, light. 1x is 100 %, 2x is 200 % (the same snapshot at twice the scale).");

    const auto write = [&] (const char* place, const LookToPaint& look, const ModeToPaint& mode, float scale, const juce::Image& picture)
    {
        writePicture (folder.getChildFile (place).getChildFile (juce::String (look.name) + "-" + mode.name + "-"
                                                                + (scale > 1.5f ? "2x" : "1x") + ".png"),
                      picture);
    };

    const auto snapshot = [&] (juce::Rectangle<int> area, float scale)
    { return screen.window.createComponentSnapshot (area, true, scale); };

    for (const auto& look : looks)
    {
        for (const auto& mode : modes)
        {
            lookAndFeel.setTheme (phazite::ui::getThemeFor (look.look, mode.mode));
            phazite::ui::refreshTheme (screen.window);
            phazite::ui::refreshTheme (modulatorWindow);
            phazite::ui::refreshTheme (sheetWindow);
            Mouse (screen.window).moveTo ({ -100, -100 });
            juce::Component::unfocusAllComponents();
            settle (100);
            INFO (look.name << " " << mode.name);
            const auto background = phazite::ui::getPalette (screen.shell).surface;

            // Every track's header, all playing but Track 10, in a window tall enough for them all.
            screen.window.setSize (1920, 1700);
            screen.showView<phazite::ui::Playlist> ("view.playlist");
            phazite::toggleMute (context, column[8]);
            dispatchPendingMessages();
            settle (50);
            {
                juce::Rectangle<int> headersArea;

                for (auto* header : findAll<phazite::ui::TrackHeader> (screen.shell))
                    if (header->isShowing())
                        headersArea = headersArea.isEmpty()
                                          ? screen.window.getLocalArea (header, header->getLocalBounds())
                                          : headersArea.getUnion (screen.window.getLocalArea (header, header->getLocalBounds()));

                for (const auto scale : { 1.0f, 2.0f })
                    write ("column", look, mode, scale,
                           snapshot (headersArea.expanded (margin).getIntersection (screen.window.getLocalBounds()), scale));
            }

            phazite::toggleMute (context, column[8]);
            screen.window.setSize (1920, 1080);
            dispatchPendingMessages();

            // The playlist's headers and the mixer's strips: no solo, then Keys soloed; each time Bass muted.
            std::vector<juce::Image> trackPictures[2], stripPictures[2];

            for (int soloed = 0; soloed < 2; ++soloed)
            {
                phazite::toggleMute (context, tracks[1]);

                if (soloed == 1)
                    phazite::toggleSoloAlone (context, tracks[2]);

                dispatchPendingMessages();
                screen.showView<phazite::ui::Playlist> ("view.playlist");
                settle (50);
                juce::Array<juce::Component*> headers;

                for (auto* header : findAll<phazite::ui::TrackHeader> (screen.shell))
                    if (header->isShowing() && std::find (tracks.begin(), tracks.end(), header->getTrack()) != tracks.end())
                        headers.add (header);

                REQUIRE (headers.size() == 4);
                const auto headersArea = getAreaOf (screen.window, { headers[0], headers[1], headers[2], headers[3] });

                for (int s = 0; s < 2; ++s)
                    trackPictures[s].push_back (snapshot (headersArea, s == 0 ? 1.0f : 2.0f));

                screen.showView<phazite::ui::MixerView> ("view.mixer");
                settle (50);
                juce::Rectangle<int> stripsArea;

                for (auto* strip : findAll<phazite::ui::ChannelStrip> (screen.shell))
                {
                    if (strip->isShowing() && std::find (tracks.begin(), tracks.end(), strip->getTrack()) != tracks.end())
                    {
                        const auto top = screen.window.getLocalArea (strip, strip->getLocalBounds().withHeight (64));
                        stripsArea = stripsArea.isEmpty() ? top : stripsArea.getUnion (top);
                    }
                }

                REQUIRE (! stripsArea.isEmpty());

                for (int s = 0; s < 2; ++s)
                    stripPictures[s].push_back (
                        snapshot (stripsArea.expanded (margin).getIntersection (screen.window.getLocalBounds()), s == 0 ? 1.0f : 2.0f));

                phazite::toggleMute (context, tracks[1]);

                if (soloed == 1)
                    phazite::toggleSoloAlone (context, tracks[2]);

                dispatchPendingMessages();
            }

            for (int s = 0; s < 2; ++s)
            {
                write ("tracks", look, mode, s == 0 ? 1.0f : 2.0f, join (trackPictures[s], background));
                write ("strips", look, mode, s == 0 ? 1.0f : 2.0f, join (stripPictures[s], background));
            }

            // The mixer: the lead's strip's effects.
            phazite::ui::DeviceSlots* slots = nullptr;

            for (auto* found : findAll<phazite::ui::DeviceSlots> (screen.shell))
                if (found->isShowing() && findSwitches (*found).size() >= 6)
                    slots = found;

            REQUIRE (slots != nullptr);

            for (const auto scale : { 1.0f, 2.0f })
                write ("mixer-slots", look, mode, scale, snapshot (getAreaOf (screen.window, { slots }), scale));

            // The inspector's row for mute and solo: playing, then muted.
            auto& inspector = screen.showView<phazite::ui::Inspector> ("view.toggleInspector");
            settle (50);
            std::vector<juce::Image> inspectorPictures[2];

            for (int muted = 0; muted < 2; ++muted)
            {
                if (muted == 1)
                    phazite::toggleMute (context, lead);

                auto* trackSwitch = findAll<phazite::ui::TrackSwitch> (inspector).getFirst();
                REQUIRE (trackSwitch != nullptr);
                // not user text: the state's words, as the inspector shows them
                REQUIRE (runTimersUntil ([&] { return trackSwitch->getStateText() == (muted == 1 ? "Muted" : "Playing"); }));
                settle (50);
                auto* row = trackSwitch->getParentComponent();
                const auto rowArea = screen.window.getLocalArea (row, row->getLocalBounds());
                const auto inspectorArea = screen.window.getLocalArea (&inspector, inspector.getLocalBounds());
                const auto area = rowArea.withLeft (inspectorArea.getX()).withRight (inspectorArea.getRight()).expanded (0, 2 * margin);

                for (int s = 0; s < 2; ++s)
                    inspectorPictures[s].push_back (snapshot (area, s == 0 ? 1.0f : 2.0f));
            }

            phazite::toggleMute (context, lead);
            dispatchPendingMessages();
            REQUIRE (screen.registry.invoke ("view.toggleInspector")); // hidden again

            for (int s = 0; s < 2; ++s)
                write ("inspector", look, mode, s == 0 ? 1.0f : 2.0f, join (inspectorPictures[s], background));

            // The Devices view: the Synth's editor with every part on, its column; then the Stereo's.
            auto& view = screen.showInDevicesView (synth);
            auto* body = view.getShownBody();
            REQUIRE (body != nullptr);

            for (auto* partSwitch : findSwitches (*body))
            {
                if (! partSwitch->getToggleState() && partSwitch->isShowing())
                {
                    Mouse (*partSwitch).click (partSwitch->getLocalBounds().getCentre());
                    dispatchPendingMessages();
                }
            }

            juce::Component::unfocusAllComponents();
            settle (50);

            for (const auto scale : { 1.0f, 2.0f })
            {
                write ("synth-sound", look, mode, scale, snapshot (getAreaOf (screen.window, { body }), scale));
                write ("devices-view", look, mode, scale,
                       snapshot (getAreaOf (screen.window, { view.findPanel (synth), view.findPanel (delay), view.findPanel (reverb),
                                                             view.findPanel (findLast (phazite::getEffects (context, lead))) }),
                                 scale));
            }

            context.getSongSelection().selectOnly (aged);
            dispatchPendingMessages();
            auto& ageView = screen.showInDevicesView (age);
            juce::Component::unfocusAllComponents();
            settle (50);

            for (const auto scale : { 1.0f, 2.0f })
                write ("age", look, mode, scale, snapshot (getAreaOf (screen.window, { ageView.getShownBody() }), scale));

            context.getSongSelection().selectOnly (wide);
            dispatchPendingMessages();
            auto& stereoView = screen.showInDevicesView (stereo);
            auto* stereoBody = stereoView.getShownBody();
            REQUIRE (stereoBody != nullptr);
            auto* bassSwitch = findSwitches (*stereoBody).getFirst();
            REQUIRE (bassSwitch != nullptr);
            juce::Component::unfocusAllComponents();
            settle (50);

            // Round the Bass part's switch: its part and the parts beside it.
            const auto bassBounds = screen.window.getLocalArea (bassSwitch, bassSwitch->getLocalBounds());
            const auto bassArea = bassBounds.withLeft (bassBounds.getX() - 160)
                                      .withRight (bassBounds.getRight() + 90)
                                      .expanded (0, 110)
                                      .getIntersection (getAreaOf (screen.window, { stereoBody }));

            for (const auto scale : { 1.0f, 2.0f })
                write ("part-off", look, mode, scale, snapshot (bassArea, scale));

            // The container's chain, beside the column.
            context.getSongSelection().selectOnly (bus);
            dispatchPendingMessages();
            auto& containerView = screen.showInDevicesView (container);
            auto* chains = findAll<phazite::ui::ContainerEditor> (screen.shell).getFirst();
            REQUIRE (chains != nullptr);
            REQUIRE (chains->isShowing());
            juce::Component::unfocusAllComponents();
            settle (50);
            juce::ignoreUnused (containerView);

            auto* chainSwitch = findAll<phazite::ui::ChainSwitch> (*chains).getFirst();
            REQUIRE (chainSwitch != nullptr);

            for (const auto scale : { 1.0f, 2.0f })
                write ("container", look, mode, scale, snapshot (getAreaOf (screen.window, { chainSwitch->getParentComponent() }), scale));

            // The FM's operators' rows.
            context.getSongSelection().selectOnly (keysFm);
            dispatchPendingMessages();
            screen.showInDevicesView (fm);
            auto* fmEditor = findAll<phazite::ui::FmEditor> (screen.shell).getFirst();
            REQUIRE (fmEditor != nullptr);
            REQUIRE (fmEditor->isShowing());
            juce::Component::unfocusAllComponents();
            settle (50);
            {
                // Each operator's head (its switch and its button) is in the overview, the table of the operators' rows.
                auto* head = fmEditor->getOperatorHead (0).getParentComponent();
                REQUIRE (head != nullptr);
                auto* overview = head->getParentComponent();
                REQUIRE (overview != nullptr);

                for (const auto scale : { 1.0f, 2.0f })
                    write ("fm-operators", look, mode, scale, snapshot (getAreaOf (screen.window, { overview }), scale));
            }

            // The EQ's selected band's row: on, then off.
            {
                context.getSongSelection().selectOnly (tone);
                dispatchPendingMessages();
                screen.showInDevicesView (toneEq);
                auto* eqEditor = findAll<phazite::ui::EqEditor> (screen.shell).getFirst();
                REQUIRE (eqEditor != nullptr);
                REQUIRE (eqEditor->isShowing());
                juce::Component::unfocusAllComponents();
                settle (50);
                std::vector<juce::Image> pictures[2];

                for (int off = 0; off < 2; ++off)
                {
                    auto& key = eqEditor->getBandSwitch();

                    if (off == 1)
                    {
                        Mouse (key).click (key.getLocalBounds().getCentre());
                        dispatchPendingMessages();
                        juce::Component::unfocusAllComponents();
                        Mouse (screen.window).moveTo ({ -100, -100 });
                        settle (400); // the fade of what the key switched out
                    }

                    for (int each = 0; each < 2; ++each)
                        pictures[each].push_back (snapshot (getAreaOf (screen.window, { eqEditor }), each == 0 ? 1.0f : 2.0f));
                }

                auto& key = eqEditor->getBandSwitch();
                Mouse (key).click (key.getLocalBounds().getCentre());
                dispatchPendingMessages();

                for (int each = 0; each < 2; ++each)
                    write ("eq-band", look, mode, each == 0 ? 1.0f : 2.0f, join (pictures[each], background));
            }

            // The drum pad's key: playing, muted, soloed.
            {
                context.getSongSelection().selectOnly (drums);
                dispatchPendingMessages();
                screen.showInDevicesView (drumSampler);
                auto* drumEditor = findAll<phazite::ui::DrumSamplerEditor> (screen.shell).getFirst();
                REQUIRE (drumEditor != nullptr);
                REQUIRE (drumEditor->isShowing());
                juce::Component::unfocusAllComponents();
                settle (50);
                std::vector<juce::Image> pictures[2];
                auto& key = drumEditor->getPadSwitch();

                for (int state = 0; state < 3; ++state)
                {
                    if (state == 1)
                        Mouse (key).click (key.getLocalBounds().getCentre());
                    else if (state == 2)
                    {
                        Mouse (key).click (key.getLocalBounds().getCentre()); // playing again
                        Mouse (key).click (key.getLocalBounds().getCentre(), juce::ModifierKeys::rightButtonModifier);
                    }

                    dispatchPendingMessages();
                    juce::Component::unfocusAllComponents();
                    Mouse (screen.window).moveTo ({ -100, -100 });
                    settle (50);

                    for (int each = 0; each < 2; ++each)
                        pictures[each].push_back (snapshot (getAreaOf (screen.window, { drumEditor }), each == 0 ? 1.0f : 2.0f));
                }

                Mouse (key).click (key.getLocalBounds().getCentre(), juce::ModifierKeys::rightButtonModifier);
                dispatchPendingMessages();

                for (int each = 0; each < 2; ++each)
                    write ("drum-pad-key", look, mode, each == 0 ? 1.0f : 2.0f, join (pictures[each], background));
            }

            // The Multiband's bands' keys: all playing, then Mid muted and High soloed.
            {
                context.getSongSelection().selectOnly (bands);
                dispatchPendingMessages();
                screen.showInDevicesView (multiband);
                auto* multibandEditor = findAll<phazite::ui::MultibandEditor> (screen.shell).getFirst();
                REQUIRE (multibandEditor != nullptr);
                REQUIRE (multibandEditor->isShowing());
                juce::Component::unfocusAllComponents();
                settle (50);
                std::vector<juce::Image> pictures[2];

                for (int state = 0; state < 2; ++state)
                {
                    if (state == 1)
                    {
                        auto& mid = multibandEditor->getBandKey (1);
                        auto& high = multibandEditor->getBandKey (2);
                        Mouse (mid).click (mid.getLocalBounds().getCentre());
                        Mouse (high).click (high.getLocalBounds().getCentre(), juce::ModifierKeys::rightButtonModifier);
                        dispatchPendingMessages();
                        juce::Component::unfocusAllComponents();
                        Mouse (screen.window).moveTo ({ -100, -100 });
                        settle (50);
                    }

                    for (int each = 0; each < 2; ++each)
                        pictures[each].push_back (snapshot (getAreaOf (screen.window, { multibandEditor }), each == 0 ? 1.0f : 2.0f));
                }

                auto& mid = multibandEditor->getBandKey (1);
                auto& high = multibandEditor->getBandKey (2);
                Mouse (mid).click (mid.getLocalBounds().getCentre());
                Mouse (high).click (high.getLocalBounds().getCentre(), juce::ModifierKeys::rightButtonModifier);
                dispatchPendingMessages();

                for (int each = 0; each < 2; ++each)
                    write ("multiband-band-key", look, mode, each == 0 ? 1.0f : 2.0f, join (pictures[each], background));
            }

            context.getSongSelection().selectOnly (lead);
            dispatchPendingMessages();
            screen.showView<phazite::ui::Playlist> ("view.playlist");

            // The inspector with the clip, then with its notes: playing, then muted.
            for (const auto* place : { "inspector-clip", "inspector-notes" })
            {
                const auto notes = juce::String (place) == "inspector-notes";
                auto& selection = context.getSongSelection();

                if (notes)
                {
                    selection.setNoteClips ({ clip });
                    selection.selectNotes ({ c4, e4 });
                }
                else
                {
                    selection.selectOnly (clip);
                }

                dispatchPendingMessages();
                auto& shown = screen.showView<phazite::ui::Inspector> ("view.toggleInspector");
                juce::Component::unfocusAllComponents();
                settle (50);
                std::vector<juce::Image> pictures[2];

                for (int muted = 0; muted < 2; ++muted)
                {
                    auto* plays = dynamic_cast<juce::Button*> (findComponentWithTitle (shown, "Plays"));
                    REQUIRE (plays != nullptr);

                    if (muted == 1)
                    {
                        Mouse (*plays).click (plays->getLocalBounds().getCentre());
                        dispatchPendingMessages();
                        juce::Component::unfocusAllComponents();
                        Mouse (screen.window).moveTo ({ -100, -100 });
                        settle (50);
                    }

                    for (int each = 0; each < 2; ++each)
                        pictures[each].push_back (snapshot (getAreaOf (screen.window, { &shown }), each == 0 ? 1.0f : 2.0f));
                }

                auto* plays = dynamic_cast<juce::Button*> (findComponentWithTitle (shown, "Plays"));
                REQUIRE (plays != nullptr);
                Mouse (*plays).click (plays->getLocalBounds().getCentre());
                dispatchPendingMessages();
                REQUIRE (screen.registry.invoke ("view.toggleInspector")); // hidden again

                for (int each = 0; each < 2; ++each)
                    write (place, look, mode, each == 0 ? 1.0f : 2.0f, join (pictures[each], background));
            }

            context.getSongSelection().selectOnly (lead);
            dispatchPendingMessages();

            // The modulators' title rows, and the states sheet.
            auto* firstPower = findSwitches (modulators.first).getFirst();
            REQUIRE (firstPower != nullptr);
            // Each editor's title row: its name, and its switch at its right end.
            const auto rowHeight = modulatorWindow.getLocalArea (firstPower, firstPower->getLocalBounds()).getBottom() + margin;
            const auto titleRow = [&] (juce::Component& editor)
            { return juce::Rectangle<int> (editor.getX(), 0, editor.getWidth(), rowHeight); };
            modulatorWindow.repaint();
            sheetWindow.repaint();

            for (const auto scale : { 1.0f, 2.0f })
            {
                write ("modulator", look, mode, scale,
                       join ({ modulatorWindow.createComponentSnapshot (titleRow (modulators.first), true, scale),
                               modulatorWindow.createComponentSnapshot (titleRow (modulators.second), true, scale) },
                             background, true));
                write ("states", look, mode, scale, sheetWindow.createComponentSnapshot (sheetWindow.getLocalBounds(), true, scale));
            }
        }
    }

    folder.getChildFile ("manifest.txt").replaceWithText (manifest.joinIntoString ("\n") + "\n");
}
