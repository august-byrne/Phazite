// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist, the piano roll and the audio clip editor frame by frame while they follow the playhead, painted as the screen shows them, by each
// of JUCE's renderers that Phazite's windows paint with (Direct2D on Windows, the software renderer on Linux): nothing
// beside the time line changes, what the time line shows moves exactly as far as the song played, and what stays in view
// stays put on the screen's pixels. Each of these broke as the owner watched the song play (docs/archive/performance-audit.md,
// section 16).
#include "SharedNotes.h"
#include "TestEngine.h"
#include "UiTestHelpers.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/transport/internal/Playback.h"
#include "song/arrangement/AudioClipModel.h"
#include "song/arrangement/PlaylistModel.h"
#include "song/arrangement/internal/Clips.h"
#include "song/arrangement/internal/Sections.h"
#include "song/arrangement/internal/Selection.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/automation/AutomationModel.h"
#include "song/chords/ChordModel.h"
#include "song/mixer/MixerModel.h"
#include "song/notes/internal/Notes.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/internal/Playhead.h"
#include "song/transport/internal/Tempo.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/playlist/ClipComponent.h"
#include "ui/playlist/Playlist.h"
#include "ui/theme/LookAndFeel.h"

#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace
{
phazite::BeatPosition beats (double b)
{
    return phazite::BeatPosition::fromBeats (b);
}

// Parts of a pixel the song is past a whole one at a frame, either side of a half: not multiples of 1/64, which round
// exactly where the renderer's own rounding doesn't (docs/archive/performance-audit.md, section 16, "The rain that blinked").
constexpr std::array<double, 6> parts { 0.137, 0.462, 0.731, 0.918, 0.283, 0.594 };

// Each test runs once for each renderer, each frame painted by it: the platform's own (Direct2D on Windows) and JUCE's
// software renderer, which Linux's windows paint with. They round edges and curves each their own way.
const juce::ImageType& eachRenderer()
{
    static const juce::NativeImageType native;
    static const juce::SoftwareImageType software;
    const juce::ImageType* renderer = &native;

    // Both reached at each run, so that doctest finds them both: it enters one a run.
    SUBCASE ("The platform's renderer")
    {
        renderer = &native;
    }

    SUBCASE ("The software renderer")
    {
        renderer = &software;
    }

    return *renderer;
}

// Where two frames differ in an area: how many pixels, and the first. Each pixel of the second is compared with the one so
// many columns right of it in the first (as far as what it shows moved left), but in the columns skipped, in either frame
// (the playhead's, which stays on its column). Unmoved, a pixel may differ by the rounding of a channel; moved, by a tenth of
// a channel's range: a curve (a note's rounded corner, a velocity's ball) drawn at another place on the screen is cut into
// straight pieces there a little differently by the software renderer, which works that out in floating point where the
// curve is (juce::PathFlatteningIterator), so that its edge pixels came out up to 19 levels apart (Linux CI, 2026-11-11).
// What these tests guard against moves whole edges and lines by a pixel or more, which changes pixels by far more.
struct Difference
{
    int pixels = 0;
    juce::Point<int> first { -1, -1 };
};

Difference compare (const juce::Image& before, const juce::Image& after, juce::Rectangle<int> area, int moved = 0,
                    juce::Range<int> skipped = {}, juce::Rectangle<int> excluded = {})
{
    const auto tolerance = moved == 0 ? 2 : 25;
    const auto near = [tolerance] (juce::uint8 x, juce::uint8 y) { return std::abs ((int) x - (int) y) <= tolerance; };
    const juce::Image::BitmapData pixelsBefore (before, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData pixelsAfter (after, juce::Image::BitmapData::readOnly);
    Difference difference;

    for (auto y = area.getY(); y < area.getBottom(); ++y)
        for (auto x = area.getX(); x + moved < area.getRight(); ++x)
        {
            if (skipped.contains (x) || skipped.contains (x + moved) || excluded.contains (x, y) || excluded.contains (x + moved, y))
                continue;

            const auto p = pixelsBefore.getPixelColour (x + moved, y), q = pixelsAfter.getPixelColour (x, y);

            if (near (p.getRed(), q.getRed()) && near (p.getGreen(), q.getGreen()) && near (p.getBlue(), q.getBlue())
                && near (p.getAlpha(), q.getAlpha()))
                continue;

            if (difference.pixels++ == 0)
                difference.first = { x, y };
        }

    return difference;
}

// A song of two tracks playing, open in a context as the app has it, which the editors show.
struct PlayingSong
{
    PlayingSong()
    {
        tracks = phazite::ensureTracks (*song, 2);
        clip = phazite::insertMidiClip (*song, tracks[0], { beats (0.0), beats (256.0) }, nullptr);
        REQUIRE (clip.isValid());
        song->getHistory().clear();
        setSong (context, song.get());
        phazite::test::dispatchPendingMessages();
    }

    ~PlayingSong()
    {
        if (phazite::isSongPlaying (*song))
            phazite::playOrStop (*song);

        setSong (context, nullptr);
    }

    // Something of everything the editors draw along the time line, between beats 33 and 47, which stay in view while the song
    // plays on from beat 40 with 16 beats in view: the first track's clip's notes (which the piano roll shows), a clip of notes
    // on the second (the piano roll's ghosts), the second track's volume automated (ramps, a bend) and the first's pan shown
    // without points (its dashed line), a section, chords, tempo changes, and time signatures with their flags in the rulers.
    void fill()
    {
        auto& s = *song;

        for (auto beat = 33.0; beat < 47.0; beat += 1.25)
            phazite::addNote (s, clip, 52 + (int) (beat * 4.0) % 24, beats (beat), phazite::BeatDuration::fromBeats (0.5),
                              40 + (int) (beat * 3.0) % 80);

        // The pedal down and up, and the bend sweeping, in its controller lane (as a stepped line, filled, with a dot at each
        // value's start), and a program change (a line with its number).
        for (auto beat = 33.0; beat < 47.0; beat += 1.75)
            phazite::addControl (s, clip, beats (beat), phazite::ControlKind::controller, 64, (int) (beat * 2.0) % 2 == 0 ? 127 : 0);

        for (auto beat = 33.0; beat < 47.0; beat += 0.125)
            phazite::addControl (s, clip, beats (beat), phazite::ControlKind::pitchWheel, 0, 8192 + (int) (std::sin (beat) * 6000.0));

        phazite::addControl (s, clip, beats (38.5), phazite::ControlKind::programChange, 0, 11);

        const auto other = phazite::insertMidiClip (s, tracks[1], { beats (41.25), beats (43.5) }, nullptr);
        REQUIRE (other.isValid());
        phazite::addNote (s, other, 64, beats (41.5), phazite::BeatDuration::fromBeats (1.0), 90);

        // More tracks than show at once, each with a clip of a note in view: the rows under the view have no headers or clips
        // yet (the playlist makes them for the rows in view, Playlist.h).
        const auto all = phazite::ensureTracks (s, 16);

        for (size_t i = 2; i < all.size(); ++i)
        {
            const auto more =
                phazite::insertMidiClip (s, all[i], { beats (33.0 + (double) i * 0.5), beats (40.0 + (double) i * 0.5) }, nullptr);
            REQUIRE (more.isValid());
            phazite::addNote (s, more, 48 + (int) i, beats (34.0 + (double) i * 0.5), phazite::BeatDuration::fromBeats (1.0), 80);
        }

        const auto volume = phazite::getVolume (context, tracks[1]);
        phazite::showAutomationLane (volume);

        for (const auto& [beat, value] :
             { std::pair { 33.5, 0.2f }, std::pair { 36.25, 0.8f }, std::pair { 38.0, 0.4f }, std::pair { 44.5, 0.6f } })
            phazite::addAutomationPoint (context, volume.getRef(), { beats (beat), value });

        phazite::showAutomationLane (phazite::getPan (context, tracks[0]));
        REQUIRE (phazite::insertSection (s, beats (34.0), { .name = "Verse", .length = phazite::BeatDuration::fromBeats (4.0) }).isValid());
        phazite::addLaneChord (context, { beats (36.0), beats (40.0) }, { 1, 0, phazite::ChordType::major, 0 });
        phazite::addLaneChord (context, { beats (40.0), beats (44.0) }, { 5, 0, phazite::ChordType::major, 0 });
        phazite::addTempoChange (s, beats (35.0), 128.0);
        phazite::addTempoChange (s, beats (42.5), 136.0);
        phazite::addTimeSignatureChange (s, beats (36.0), { 3, 4 });
        phazite::addTimeSignatureChange (s, beats (42.0), { 4, 4 });
        phazite::test::dispatchPendingMessages();
    }

    // Plays, the playhead held at a place: the tests' engine plays no blocks, so the song waits wherever it is put.
    void play()
    {
        phazite::playOrStop (*song);
        REQUIRE (phazite::isSongPlaying (*song));
        session = phazite::findPlayingSession (*song);
        REQUIRE (session != nullptr);
    }

    // A frame of the display with the song so many of the editor's pixels from its start.
    void showFrameAt (phazite::ui::TimelineEditor& editor, double pixels)
    {
        session->locate (beats (pixels / editor.getView().pixelsPerBeat));
        editor.showFrame (phazite::devices::Clock::getMilliseconds() / 1000.0);
    }

    phazite::Song::Ptr song = phazite::createSong(); // 120 BPM, 4/4
    std::vector<phazite::TrackID> tracks;
    phazite::ClipID clip; // on the first track, from the start, longer than any view here
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::PlaybackSession* session = nullptr;
};

// An editor following the playhead continuously, 16 beats in view, the song past the middle of the view.
void followContinuously (phazite::ui::TimelineEditor& editor)
{
    editor.zoomTo ({ phazite::BeatPosition(), beats (16.0) });
    editor.setFollowingPlayback (true);
    editor.setScrollingContinuously (true);
}

// An editor scrolling continuously as the song plays on past the middle of its view, a part of a pixel past a whole one at
// each frame: everything left of its time line (track headers, piano keys, the corner over them) is the same in every frame.
void checkBesideTheTimelineStaysStill (PlayingSong& song, phazite::ui::TimelineEditor& editor, phazite::test::TestWindow& window,
                                       juce::Component& timelinePart, const juce::ImageType& renderer)
{
    followContinuously (editor);
    const auto timelineLeft = editor.getLocalPoint (&timelinePart, juce::Point<int>()).x;
    REQUIRE (timelineLeft > 0);
    const juce::Rectangle<int> beside (0, 0, timelineLeft, editor.getHeight());

    song.play();
    const auto pixel = std::floor (40.0 * editor.getView().pixelsPerBeat);
    std::optional<juce::Image> first;

    for (const auto part : parts)
    {
        CAPTURE (part);
        song.showFrameAt (editor, pixel + part);
        REQUIRE (editor.getView().start.inBeats() > 0.0); // the song scrolls under the playhead
        REQUIRE_FALSE (juce::exactlyEqual (editor.getTimelineParts().getShift(), 0.0f));
        const auto frame = window.paintEverything (renderer);

        if (! first.has_value())
        {
            first = frame;
            continue;
        }

        const auto difference = compare (*first, frame, beside);
        CAPTURE (difference.first.toString().toStdString());
        CHECK (difference.pixels == 0);
    }
}

// An editor scrolling continuously as the song plays on by whole pixels, each frame at the same part of a pixel past one:
// what each shows of the time line, in every part of it (the ruler, the lanes and what is on them), is the last one's moved
// left by as many pixels as the song went, but for the playhead's columns, which stay where they are. Anything placed where
// it is in view rather than where it is in the song (rounded there, or sampled at the view's pixels) moves otherwise. What
// stays where it is over the time line's foot (the audio clip editor's file name), from its top down, isn't compared.
void checkTimelineMovesWithTheSong (PlayingSong& song, phazite::ui::TimelineEditor& editor, phazite::test::TestWindow& window,
                                    juce::Component& timelinePart, const juce::ImageType& renderer, juce::Rectangle<int> staysPut = {})
{
    followContinuously (editor);
    auto* overview = phazite::test::findComponentWithTitle (editor, "Overview");
    auto* playhead = phazite::test::findComponentWithTitle (editor, "Playhead");
    REQUIRE (overview != nullptr);
    REQUIRE (playhead != nullptr);

    // Under the overview (its thumb shows where the view is), from the time line's left edge to its right, short of a scroll bar
    // that shows over it (which stays where it is).
    const auto left = editor.getLocalPoint (&timelinePart, juce::Point<int>()).x;
    auto right = editor.getWidth();

    for (auto* bar : phazite::test::findAll<juce::ScrollBar> (editor))
        if (bar->isVisible())
            right = std::min (right, editor.getLocalArea (bar, bar->getLocalBounds()).getX());

    const auto top = editor.getLocalArea (overview, overview->getLocalBounds()).getBottom();
    auto timeline = juce::Rectangle<int> (left, top, right - left, editor.getHeight() - top);

    if (! staysPut.isEmpty())
        timeline = timeline.withBottom (staysPut.getY());

    REQUIRE (timeline.getWidth() > 400);

    // The ruler's left, where the number of the bar its start has left the view stays, with its time signature's flag
    // (TimelineRuler), and the places' labels that go under them.
    auto* ruler = phazite::test::findComponentWithTitle (editor, "Timeline");
    REQUIRE (ruler != nullptr);
    const auto rulerShown = editor.getLocalArea (ruler->getParentComponent(), ruler->getParentComponent()->getLocalBounds());
    const auto keptNumber = rulerShown.withWidth (96);

    song.play();
    const auto first = std::floor (40.0 * editor.getView().pixelsPerBeat);

    for (const auto part : { 0.137, 0.731 })
    {
        std::optional<juce::Image> before;
        auto at = first;

        for (const auto step : { 0, 1, 6, 23 })
        {
            CAPTURE (part);
            CAPTURE (step);
            at += step;
            song.showFrameAt (editor, at + part);
            phazite::test::dispatchPendingMessages(); // as the app's message loop runs between frames: what a jump left for later
            REQUIRE (editor.getTimelineParts().getShift() == doctest::Approx (part).epsilon (1.0e-4));
            const auto frame = window.paintEverything (renderer);

            if (before.has_value())
            {
                const auto line = editor.getLocalArea (playhead, playhead->getLocalBounds());
                const auto difference = compare (*before, frame, timeline, step, { line.getX(), line.getRight() }, keptNumber);
                CAPTURE (difference.first.toString().toStdString());
                CHECK (difference.pixels == 0);
            }

            before = frame;
        }
    }
}

// A playlist on a song, in a window.
struct PlaylistOn
{
    explicit PlaylistOn (PlayingSong& song)
        : playlist (commands, song.context)
    {
        phazite::test::dispatchPendingMessages();
        lanes = phazite::test::findComponentWithTitle (playlist, "Tracks");
        REQUIRE (lanes != nullptr);
    }

    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::Playlist playlist;
    phazite::test::TestWindow window { playlist, 1000, 600 };
    juce::Component* lanes = nullptr;
};

// A piano roll on a song, showing its first track's clip, in a window.
struct PianoRollOn
{
    explicit PianoRollOn (PlayingSong& song)
        : pianoRoll (commands, song.context)
    {
        getSelection (song.context).selectOnly (song.clip);
        phazite::test::dispatchPendingMessages();
        notes = phazite::test::findComponentWithTitle (pianoRoll, "Notes");
        REQUIRE (notes != nullptr);
    }

    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::PianoRoll pianoRoll;
    phazite::test::TestWindow window { pianoRoll, 1000, 600 };
    juce::Component* notes = nullptr;
};

// An audio clip editor on a song, in a window, showing a sound of its own track from beat 24 for 20 seconds, with hits in it and
// fades at its ends, its waveform's levels all read.
struct AudioClipOn
{
    explicit AudioClipOn (PlayingSong& song)
        : editor (commands, song.context, &waveforms)
    {
        const auto track = phazite::ensureTracks (*song.song, (int) phazite::getTrackIDs (*song.song).size() + 1).back();
        const auto file = phazite::test::writeHits (temp.folder.getChildFile ("Hits.wav"), 20.0, { 6.5, 7.25, 8.0, 9.5, 10.25 });
        const auto clips = phazite::importFiles (song.context, { file.getFullPathName() }, track, beats (24.0));
        REQUIRE (clips.size() == 1);
        clip = clips[0];
        phazite::setClipFollowsTempo (song.context, clip, false); // at its own speed: nothing to render
        phazite::fadeClipTo (song.context, clip, true, beats (26.0));
        song.song->getHistory().clear();

        // Its hits found before it is shown, so that every frame has them (the editor looks for those still to come a few times a
        // second, which could be between two of the frames); then its waveform's levels read, its file let go.
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::getTransients (song.context, clip).has_value(); }));
        REQUIRE (phazite::getTransients (song.context, clip)->size() == 5);
        editor.showClip (clip);
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [&]
            {
                editor.tickNow();
                window.paintEverything();
                const auto files = waveforms.countFiles();
                return files.opens > 0 && files.readersAlive == 0;
            }));

        audio = &editor.getWaveformComponent();
        auto* label = phazite::test::findComponentWithTitle (editor, "Audio file");
        REQUIRE (label != nullptr);
        fileLabel = editor.getLocalArea (label, label->getLocalBounds());
    }

    phazite::test::TemporaryFolder temp;
    phazite::ClipID clip;
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    phazite::ui::AudioClipEditor editor;
    phazite::test::TestWindow window { editor, 1000, 400 };
    juce::Component* audio = nullptr;
    juce::Rectangle<int> fileLabel; // at the audio's foot, which stays where it is
};
} // namespace

TEST_CASE ("Scrolling continuously, the track headers and the corner over them stay still while the song glides under the playhead")
{
    // The owner, 2026-11-11: the track headers' right edge flickered while the playlist followed the playhead. The lanes and
    // the time bar's parts, moved left by a part of a pixel, painted over the column beside them at every frame that moved them
    // that way, and not at the others.
    const auto& renderer = eachRenderer();
    PlayingSong song;
    PlaylistOn shown (song);
    checkBesideTheTimelineStaysStill (song, shown.playlist, shown.window, *shown.lanes, renderer);
}

TEST_CASE ("Scrolling continuously, the piano keys and the velocity lane's name stay still while the song glides under the playhead")
{
    // As the playlist's headers: the notes and the velocities, moved left by a part of a pixel, painted over the column beside
    // them.
    const auto& renderer = eachRenderer();
    PlayingSong song;
    PianoRollOn shown (song);
    checkBesideTheTimelineStaysStill (song, shown.pianoRoll, shown.window, *shown.notes, renderer);
}

TEST_CASE ("Scrolling continuously, everything on the playlist's time line moves with the song, as far as it played")
{
    // The owner, 2026-11-09 and 2026-11-10: every other grid line wiggled and clips' edges flickered, rounded where they were in
    // view; an automation lane's line wobbled, worked out at the view's pixels; and a lane's dashed line stood still, its dashes
    // started where each paint began, while the grid glided past it (2026-11-11).
    const auto& renderer = eachRenderer();
    PlayingSong song;
    song.fill();
    PlaylistOn shown (song);
    checkTimelineMovesWithTheSong (song, shown.playlist, shown.window, *shown.lanes, renderer);
}

TEST_CASE ("Scrolling continuously, what listeners wrote moves above the tracks with the song, as far as it played")
{
    // Marks with their words, cut where the next one starts, and those of notes near one another, which share one.
    const auto& renderer = eachRenderer();
    phazite::test::SharedNotes shared;
    std::vector<phazite::test::SharingStandIn::Note> written;

    for (const auto bar : { 9.5, 10.0, 10.1, 10.6, 11.0, 11.02, 11.9, 12.3 })
    {
        const auto number = (int) written.size() + 1;
        written.push_back ({ .id = "note-" + juce::String (number),
                             .bar = bar,
                             .text = "Words of some length, of note " + juce::String (number),
                             .name = "Mia",
                             .isDone = number % 3 == 0 });
    }

    shared.server.setNotes ("friends", written);
    shared.server.setNotes ("band", {});
    auto& notes = shared.startAndLook().notes;
    PlayingSong song;
    song.fill();
    PlaylistOn shown (song);
    shown.playlist.setListenerNotes (&notes);
    shown.playlist.setListenerNotesShown (true);
    phazite::test::dispatchPendingMessages();
    const auto& strip = *phazite::test::findAll<phazite::ui::ListenerNotesLane> (shown.playlist).getFirst();
    REQUIRE (strip.isVisible());
    REQUIRE (strip.getNumMarks() >= 4);
    checkTimelineMovesWithTheSong (song, shown.playlist, shown.window, *shown.lanes, renderer);
}

TEST_CASE ("Scrolling continuously, everything on the piano roll's time line moves with the song, as far as it played")
{
    const auto& renderer = eachRenderer();
    PlayingSong song;
    song.fill();
    PianoRollOn shown (song);
    checkTimelineMovesWithTheSong (song, shown.pianoRoll, shown.window, *shown.notes, renderer);
}

TEST_CASE ("Scrolling continuously, everything on the audio clip editor's time line moves with the song, as far as it played")
{
    const auto& renderer = eachRenderer();
    PlayingSong song;
    song.fill();
    AudioClipOn on (song);
    checkTimelineMovesWithTheSong (song, on.editor, on.window, *on.audio, renderer, on.fileLabel);
}

TEST_CASE ("Scrolling continuously, the piano roll's controller lane moves with the song, as far as it played")
{
    // Its steps, their fills and dots, a bend's line about its middle and a program change's number, as the note grid's notes.
    const auto& renderer = eachRenderer();
    PlayingSong song;
    song.fill();
    PianoRollOn shown (song);

    for (const auto& lane : { phazite::ControlLane { phazite::ControlKind::controller, 64, 1 },
                              phazite::ControlLane { phazite::ControlKind::pitchWheel, 0, 1 },
                              phazite::ControlLane { phazite::ControlKind::programChange, 0, 1 } })
    {
        CAPTURE (lane.getName().toStdString());
        shown.pianoRoll.showLane (lane);
        checkTimelineMovesWithTheSong (song, shown.pianoRoll, shown.window, *shown.notes, renderer);

        if (phazite::isSongPlaying (*song.song))
            phazite::playOrStop (*song.song);
    }
}

TEST_CASE ("Scrolling continuously, the tags of clips the view's edges cut stay put on the screen while the clips glide under them")
{
    // A clip's name, and an alias's mark, stay in view while the view's edge cuts the clip, as FL Studio keeps a clip's label
    // on screen (ClipComponent::paintTags()): kept at the lanes' own edges, which scrolling continuously moves by parts of a
    // pixel, they went back and forth by up to a pixel at every frame.
    const auto& renderer = eachRenderer();
    PlayingSong song;
    auto& s = *song.song;

    // With the playhead at beat 40 and 16 beats in view, from beat 32 to 48: a named clip across the left edge, and an alias
    // across the right.
    const auto named = phazite::insertMidiClip (s, song.tracks[1], { beats (24.0), beats (39.0) }, nullptr);
    const auto original = phazite::insertMidiClip (s, song.tracks[1], { beats (41.0), beats (43.0) }, nullptr);
    REQUIRE (named.isValid());
    REQUIRE (original.isValid());
    phazite::renameClips (s, { named }, "Hook");
    const auto aliases = phazite::copyClips (s, { original }, true);
    REQUIRE (aliases.size() == 1);
    phazite::moveClip (s, aliases[0], beats (46.5), song.tracks[1]);
    phazite::test::dispatchPendingMessages();

    PlaylistOn shown (song);
    followContinuously (shown.playlist);
    const auto lanesArea = shown.playlist.getLocalArea (shown.lanes, shown.lanes->getLocalBounds()).withTrimmedRight (1);
    song.play();

    const auto pixel = std::floor (40.0 * shown.playlist.getView().pixelsPerBeat);
    std::optional<juce::Image> first;
    juce::Rectangle<int> name, mark;

    for (const auto part : parts)
    {
        CAPTURE (part);
        song.showFrameAt (shown.playlist, pixel + part);
        REQUIRE_FALSE (juce::exactlyEqual (shown.playlist.getTimelineParts().getShift(), 0.0f));

        // Inside each tag, clear of its rounded corners: the name's at the left of what shows of its clip, the mark's at the
        // right of what shows of the alias, both on the clips' row.
        if (! first.has_value())
        {
            const phazite::ui::ClipComponent* clip = nullptr;

            for (auto* each : phazite::test::findAll<phazite::ui::ClipComponent> (shown.playlist))
                if (each->getClip() == named)
                    clip = each;

            REQUIRE (clip != nullptr);
            using phazite::ui::ClipLabelTint::height, phazite::ui::ClipLabelTint::margin;
            const auto row = shown.playlist.getLocalArea (clip, clip->getLocalBounds());
            const auto inside = (int) std::ceil (phazite::ui::ClipLabelTint::corner) + 2; // clear of a tag's rounded corners
            const auto marksWidth = phazite::ui::ClipLabelTint::iconSize + 2 * phazite::ui::ClipLabelTint::iconGap;
            const auto tagTop = row.getY() + margin + inside, tagHeight = height - 2 * inside;
            name = { lanesArea.getX() + margin + inside, tagTop, 12, tagHeight };
            mark = { lanesArea.getRight() - margin - marksWidth + inside, tagTop, marksWidth - 2 * inside, tagHeight };
        }

        const auto frame = shown.window.paintEverything (renderer);

        if (! first.has_value())
        {
            first = frame;
            continue;
        }

        const auto nameDifference = compare (*first, frame, name);
        const auto markDifference = compare (*first, frame, mark);
        CAPTURE (nameDifference.first.toString().toStdString());
        CAPTURE (markDifference.first.toString().toStdString());
        CHECK (nameDifference.pixels == 0);
        CHECK (markDifference.pixels == 0);
    }
}

TEST_CASE ("At a display scale of 150 %, the view starts on the screen's whole pixels however it moves, so that edges stay sharp")
{
    // Known bug 17 until 2026-11-11: the view started on the editor's whole pixels, which at 150 % are half a screen pixel
    // apart, so that notes' edges, drawn on the screen's pixels (TimelineView::beatToEdge()), were sharp in one view and soft
    // in the next (after a page turned, the song stopped, or the view scrolled).
    struct ScopedScale
    {
        explicit ScopedScale (float scale) { juce::Desktop::getInstance().setGlobalScaleFactor (scale); }
        ~ScopedScale() { juce::Desktop::getInstance().setGlobalScaleFactor (1.0f); }
    } scale (1.5f);

    PlayingSong song;
    PianoRollOn shown (song);
    auto& roll = shown.pianoRoll;
    const auto& view = roll.getView();
    const auto onScreenPixels = [] (double editorPixels)
    { return std::abs (editorPixels * 1.5 - std::round (editorPixels * 1.5)) < 1.0e-6; };
    const auto checkView = [&view, &onScreenPixels]
    {
        CHECK (onScreenPixels (view.start.inBeats() * view.pixelsPerBeat));

        for (const auto beat : { 0.37, 5.5, 9.123, 17.0 })
            CHECK (onScreenPixels (view.beatToEdge (beats (beat), 1.5f)));
    };

    // Put anywhere, or zoomed, the view is two of the editor's pixels apart from the song's start, three of the screen's.
    CHECK (roll.getEditorView().getStep() == 2);

    for (const auto beat : { 3.1, 7.77, 12.345, 31.0 })
    {
        CAPTURE (beat);
        roll.setViewStart (beats (beat));
        checkView();
    }

    roll.zoomAround (123.0, 1.37);
    checkView();

    // Scrolling continuously, the view steps by them too, the song gliding by less than a step between.
    followContinuously (roll);
    song.play();

    for (const auto part : parts)
    {
        CAPTURE (part);
        song.showFrameAt (roll, std::floor (40.0 * view.pixelsPerBeat) + part);
        REQUIRE (view.start.inBeats() > 0.0);
        CHECK (onScreenPixels (view.start.inBeats() * view.pixelsPerBeat));
        CHECK (roll.getTimelineParts().getShift() >= 0.0f);
        CHECK (roll.getTimelineParts().getShift() < 2.0f);
    }
}

namespace
{
// Where two frames differ in an area, the second scrolled up by so many rows of pixels: each pixel of the second is compared
// with the one so many rows under it in the first (as far as what it shows moved up).
Difference compareScrolledUp (const juce::Image& before, const juce::Image& after, juce::Rectangle<int> area, int moved)
{
    const juce::Image::BitmapData pixelsBefore (before, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData pixelsAfter (after, juce::Image::BitmapData::readOnly);
    const auto near = [] (juce::uint8 x, juce::uint8 y) { return std::abs ((int) x - (int) y) <= 2; };
    Difference difference;

    for (auto y = area.getY(); y + moved < area.getBottom(); ++y)
        for (auto x = area.getX(); x < area.getRight(); ++x)
        {
            const auto p = pixelsBefore.getPixelColour (x, y + moved), q = pixelsAfter.getPixelColour (x, y);

            if (near (p.getRed(), q.getRed()) && near (p.getGreen(), q.getGreen()) && near (p.getBlue(), q.getBlue())
                && near (p.getAlpha(), q.getAlpha()))
                continue;

            if (difference.pixels++ == 0)
                difference.first = { x, y };
        }

    return difference;
}
} // namespace

TEST_CASE ("Scrolling the rows, each frame shows every row once, whole, its header beside it, however late its header was made")
{
    // Only the rows in view, and one more at either end, have headers and clips (Playlist.h): as the rows scroll up a few pixels
    // a frame, each frame is the last one moved up, the headers and clips coming into view made before they show; and each is
    // what a playlist made afresh at that place shows.
    const auto& renderer = eachRenderer();
    PlayingSong song;
    song.fill();
    PlaylistOn shown (song);
    auto* column = phazite::test::findComponentWithTitle (shown.playlist, "Track headers");
    REQUIRE (column != nullptr);

    const auto rowsBarOf = [] (juce::Component& playlist) -> juce::ScrollBar*
    {
        for (auto* each : phazite::test::findAll<juce::ScrollBar> (playlist))
            if (each->isVertical() && each->getParentComponent() == &playlist)
                return each;

        return nullptr;
    };

    auto* bar = rowsBarOf (shown.playlist);
    REQUIRE (bar != nullptr);
    const auto end = bar->getMaximumRangeLimit() - bar->getCurrentRangeSize();
    REQUIRE (end > 200.0); // more rows than show at once

    // The headers and the lanes, left of the rows' scroll bar, which moves, above the line along the window's foot, which
    // stays. Its top row is left to the playlist made afresh: a header's switch cut by the column's top edge draws its last
    // row a little otherwise there than whole a frame before (the renderers' clipping), as a fresh playlist draws it too.
    const auto area = shown.window.getLocalArea (column, column->getLocalBounds())
                          .withRight (shown.window.getLocalArea (&shown.playlist, bar->getBounds()).getX())
                          .withTrimmedBottom (1);
    constexpr int step = 7;

    // The software renderer draws a frame as the one before moved up, to the pixel. The platform's is allowed a few pixels a
    // frame: Direct2D without a graphics card (GitHub's runners, 2026-11-17) drew 3 to 12 of them otherwise, in a header's
    // switch as it passed a line some 100 rows above the window's foot, once a row, in frames that were to the pixel what
    // a playlist made afresh shows (the check below, which passed there): its rounding of an edge by where it is, as far
    // as its log tells, not a row drawn twice or late, which differs by thousands. This PC's draws them alike.
    const auto isSoftware = dynamic_cast<const juce::SoftwareImageType*> (&renderer) != nullptr;
    const auto pixelsAllowed = isSoftware ? 0 : 16;
    const auto moving = area.withTrimmedTop (1);
    auto before = shown.window.paintEverything (renderer);
    auto frames = 0;

    for (auto at = (double) step; at <= end; at += step)
    {
        CAPTURE (at);
        bar->setCurrentRangeStart (at, juce::sendNotificationSync);
        phazite::test::dispatchPendingMessages();
        const auto frame = shown.window.paintEverything (renderer);
        const auto moved = compareScrolledUp (before, frame, moving, step);
        CAPTURE (moving.toString().toStdString());
        CAPTURE (moved.first.toString().toStdString());
        CHECK (moved.pixels <= pixelsAllowed);

        // Every few frames (a playlist made afresh takes a while), what one made afresh at this place shows.
        if (++frames % 6 == 0)
        {
            PlaylistOn fresh (song);
            auto* freshBar = rowsBarOf (fresh.playlist);
            REQUIRE (freshBar != nullptr);
            freshBar->setCurrentRangeStart (at, juce::sendNotificationSync);
            phazite::test::dispatchPendingMessages();
            const auto asFresh = compare (frame, fresh.window.paintEverything (renderer), area);
            CAPTURE (asFresh.first.toString().toStdString());
            CHECK (asFresh.pixels == 0);
        }

        before = frame;
    }
}

TEST_CASE ("A clip dragged and held past the playlist's right edge scrolls the view once a frame, the clip under the pointer in "
           "each frame, whether the mouse reports many times a frame or once in several")
{
    // While the display's frames come, a drag past an edge scrolls the view at each frame, as far as the frame's time takes it
    // at the edge's speed, and places what it drags again from the view the frame shows (TimelineEditor::autoScroll()): the
    // mouse's reports between frames move nothing of the view, and the clip shows under the pointer in every frame, as far on
    // after so many frames however often the mouse reported meanwhile.
    std::vector<double> viewsAfter;

    for (const auto reportsPerFrame : { 16, 0 }) // 0: one report every third frame
    {
        CAPTURE (reportsPerFrame);
        PlayingSong song;
        PlaylistOn on (song);
        auto& playlist = on.playlist;
        auto& lanes = *on.lanes;
        const auto clip = phazite::insertMidiClip (*song.song, song.tracks[1], { beats (2.0), beats (4.0) }, nullptr);
        REQUIRE (clip.isValid());
        auto grid = playlist.getGrid();
        grid.snap = false; // the clip goes exactly as far as the pointer
        playlist.setGrid (grid);
        playlist.zoomTo ({ beats (0.0), beats (32.0) });
        phazite::test::dispatchPendingMessages();
        playlist.setScrollingAtFrames (true);

        const auto findShown = [&playlist, &lanes, clip]
        {
            for (auto* component : phazite::test::findAll<phazite::ui::ClipComponent> (playlist))
                if (component->getClip() == clip)
                    return lanes.getLocalArea (component, component->getLocalBounds());

            return juce::Rectangle<int>();
        };

        const auto shownAtPress = findShown();
        REQUIRE_FALSE (shownAtPress.isEmpty());
        const auto press = shownAtPress.getPosition().translated (10, shownAtPress.getHeight() * 3 / 4);
        const auto pressBeat = playlist.getView().xToBeat (press.x).inBeats();
        const auto startOf = [&song, clip] { return phazite::getClipRange (*song.song, clip).getStart().inBeats(); };
        const auto startAtPress = startOf();
        phazite::test::Mouse mouse (lanes);
        mouse.press (press);

        // Near the right edge, inside it, where the drag scrolls the view on.
        const juce::Point<int> held (lanes.getWidth() - 8, press.y);
        mouse.setEventInterval (reportsPerFrame > 0 ? 1 : 50);
        mouse.dragTo (held);
        const auto first = playlist.getView().start;
        auto seconds = 100.0;
        auto lastPlace = first.inBeats() * playlist.getView().pixelsPerBeat;
        auto pointer = held;

        for (int frame = 0; frame < 30; ++frame)
        {
            CAPTURE (frame);

            // The mouse's reports before the frame, a pixel up or down: none moves the view.
            const auto start = playlist.getView().start;
            const auto reports = reportsPerFrame > 0 ? reportsPerFrame : (frame % 3 == 0 ? 1 : 0);

            for (int report = 0; report < reports; ++report)
            {
                pointer = held.translated (0, pointer.y == held.y ? 1 : 0);
                mouse.dragTo (pointer);
            }

            CHECK (playlist.getView().start == start);

            seconds += 1.0 / 60.0;
            playlist.showFrame (seconds);

            // On by no more than the fastest drag scroll's share of a frame, and never back.
            const auto place = playlist.getView().start.inBeats() * playlist.getView().pixelsPerBeat;
            CHECK (place >= lastPlace);
            CHECK (place - lastPlace <= 3000.0 / 60.0 + 1.0);
            lastPlace = place;

            // The clip where the pointer has it in the view the frame shows, in the song and on the screen.
            const auto expected = startAtPress + playlist.getView().xToBeat (pointer.x).inBeats() - pressBeat;
            CHECK (startOf() == doctest::Approx (expected).epsilon (1.0e-9));
            const auto shown = findShown();
            REQUIRE_FALSE (shown.isEmpty());
            CHECK (std::abs (shown.getX() - (pointer.x - 10)) <= 1);
        }

        CHECK (playlist.getView().start > first); // it scrolled
        viewsAfter.push_back (playlist.getView().start.inBeats() * playlist.getView().pixelsPerBeat);
        mouse.release();
    }

    // As far after as many frames, however often the mouse reported.
    REQUIRE (viewsAfter.size() == 2);
    CHECK (std::abs (viewsAfter[0] - viewsAfter[1]) <= 2.0);
}
