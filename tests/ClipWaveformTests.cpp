// SPDX-License-Identifier: AGPL-3.0-or-later
// The waveforms of audio clips (src/ui/playlist/ClipWaveform.h), from Phazite's own cache of their files' levels: one opens its
// file and loads in the background and draws where the clip's file has audio, nothing past it; a second clip of the same
// file draws as soon as its file is open, its levels from the cache.
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/engine/AudioFiles.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"
#include "ui/playlist/ClipWaveform.h"

#include <atomic>
#include <set>

namespace
{
// Writes a sound of silence but for a burst at full scale from one time to another, in seconds.
juce::File writeBurst (const juce::File& file, double seconds, double from, double to)
{
    constexpr double sampleRate = 44100.0;
    juce::AudioBuffer<float> buffer (1, (int) (seconds * sampleRate));
    buffer.clear();

    for (auto i = (int) (from * sampleRate); i < (int) (to * sampleRate); ++i)
        buffer.setSample (0, i, (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / sampleRate));

    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);

    if (auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (1).withBitsPerSample (16)))
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());

    return file;
}

// Writes a tone over a file in its place, as long as it was, without deleting it first (a thumbnail's reader may still hold
// it open, which Windows lets write to but not delete), and gives it a modification time a minute later.
void writeToneInPlace (const juce::File& file, double seconds, float amplitude)
{
    constexpr double sampleRate = 44100.0;
    const auto modified = file.getLastModificationTime();
    juce::AudioBuffer<float> buffer (1, (int) (seconds * sampleRate));

    for (int i = 0; i < buffer.getNumSamples(); ++i)
        buffer.setSample (0, i, amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * 220.0 * i / sampleRate));

    {
        auto out = std::make_unique<juce::FileOutputStream> (file);
        REQUIRE (out->openedOk());
        REQUIRE (out->setPosition (0));
        REQUIRE (out->truncate().wasOk());
        std::unique_ptr<juce::OutputStream> stream = std::move (out);

        if (auto writer = juce::WavAudioFormat().createWriterFor (
                stream, juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (1).withBitsPerSample (16)))
            writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    }

    REQUIRE (file.setLastModificationTime (modified + juce::RelativeTime::minutes (1.0)));
}

// How many pixels of an image's columns, from one to another, a waveform lit.
int countLit (const juce::Image& image, int fromX, int toX)
{
    auto lit = 0;

    for (int x = fromX; x < toX; ++x)
        for (int y = 0; y < image.getHeight(); ++y)
            if (image.getPixelAt (x, y).getAlpha() > 0)
                ++lit;

    return lit;
}

// How many heights the top of a waveform's columns comes to, each column's first pixel more than half lit from the top: a
// level's step is flat (one or two), samples drawn close in a curve.
size_t countTops (const juce::Image& image)
{
    std::set<int> found;

    for (int x = 0; x < image.getWidth(); ++x)
        for (int y = 0; y < image.getHeight(); ++y)
            if (image.getPixelAt (x, y).getAlpha() > 128)
            {
                found.insert (y);
                break;
            }

    return found.size();
}

// A waveform painted over an image, its span reaching a clip's length past the clip's end.
juce::Image paint (phazite::ui::ClipWaveform& waveform, phazite::BeatRange span)
{
    juce::Image image (juce::Image::ARGB, 400, 60, true);
    juce::Graphics g (image);
    g.setColour (juce::Colours::white);
    waveform.paintSpan (g, image.getBounds(), span);
    return image;
}
} // namespace

TEST_CASE ("A clip's waveform loads in the background and draws where its file has audio; another clip of the file draws from the "
           "cache")
{
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Waves", error);
    REQUIRE (project != nullptr);
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    setSong (context, &project->getSong());

    // A second of sound at 120 BPM: two beats, from the song's start.
    const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 1.0);
    const auto track = phazite::getTrackIDs (project->getSong()).front();
    const auto clips = phazite::importFiles (context, { file.getFullPathName() }, track, phazite::BeatPosition());
    REQUIRE (clips.size() == 1);

    // What shows it is told as its levels load, to paint it again.
    auto loads = 0;
    auto waveform = waveforms.makeWaveform (context, clips[0], [&loads] { ++loads; });
    REQUIRE (waveform != nullptr);

    // The clip's two beats, then two more past its end, where its file has no audio.
    const phazite::BeatRange span { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (4.0) };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return countLit (paint (*waveform, span), 0, 190) > 190 * 10; }));
    CHECK (phazite::test::dispatchMessagesUntil ([&loads] { return loads > 0; })); // its message can come after the levels
    const auto image = paint (*waveform, span);
    CHECK (countLit (image, 210, 400) == 0);

    // Another waveform of the same file has its levels from the cache as soon as its file is open: at once, without a
    // message of more levels read.
    auto loadsAgain = 0;
    auto again = waveforms.makeWaveform (context, clips[0], [&loadsAgain] { ++loadsAgain; });
    paint (*again, span);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&loadsAgain] { return loadsAgain > 0; }));
    CHECK (countLit (paint (*again, span), 0, 190) > 190 * 10);

    setSong (context, nullptr);
}

TEST_CASE ("A clip's waveform shows its file anew once an ask of the disk finds it written again, and a paint never asks the disk "
           "(known bug 198)")
{
    // The second review of known bug 198: each paint asked the disk about the clip's file, twice at every paint for a file
    // that isn't there (which the record of identities never trusts, model/engine/AudioFiles.h), and a file written again
    // showed only at the clip's next paint. Now a paint reads what the record knows, and the record's listeners tell the
    // waveform of a file found written again (by the player's next plan, here an ask as it makes).
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Waves", error);
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    setSong (context, &song);

    // A second of a loud tone: two beats at 120 BPM, its file asked about as a plan asks.
    const auto track = phazite::getTrackIDs (song).front();
    const auto clips = phazite::importFiles (
        context, { phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 1.0, 220.0, 0.9f).getFullPathName() }, track,
        phazite::BeatPosition());
    REQUIRE (clips.size() == 1);
    const auto file = phazite::getClipFile (song, clips[0]);
    phazite::askFileIdentity (file);

    auto loads = 0;
    auto waveform = waveforms.makeWaveform (context, clips[0], [&loads] { ++loads; });
    REQUIRE (waveform != nullptr);
    const phazite::BeatRange span { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (2.0) };
    const auto lit = [&] { return countLit (paint (*waveform, span), 0, 400); };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return lit() > 400 * 40; }));
    phazite::test::dispatchPendingMessages(); // every level loaded

    // Written again in its place, quiet, a minute later: the waveform is told to paint again as an ask finds it, and shows
    // the file as it is now.
    writeToneInPlace (file, 1.0, 0.05f);
    const auto loadsBefore = loads;
    phazite::askFileIdentity (file);
    // Nothing shows while it is opened again, then its new levels: the cache doesn't give the old ones.
    CHECK (loads > loadsBefore);
    CHECK (phazite::test::dispatchMessagesUntil (
        [&]
        {
            const auto now = lit();
            return now > 0 && now < 400 * 10;
        }));

    // A clip of a file that isn't there, painted again and again: the disk never asked.
    const auto goneClips =
        phazite::importFiles (context, { phazite::test::writeSound (temp.folder.getChildFile ("Gone.wav"), 1.0).getFullPathName() }, track,
                              phazite::BeatPosition::fromBeats (4.0));
    REQUIRE (goneClips.size() == 1);
    const auto gone = phazite::getClipFile (song, goneClips[0]);
    REQUIRE (gone.deleteFile());
    phazite::askFileIdentity (gone);
    auto missing = waveforms.makeWaveform (context, goneClips[0], {});
    REQUIRE (missing != nullptr);
    const phazite::BeatRange goneSpan { phazite::BeatPosition::fromBeats (4.0), phazite::BeatPosition::fromBeats (6.0) };
    paint (*missing, goneSpan);
    const auto asked = phazite::countFileIdentityAsks();

    for (int i = 0; i < 20; ++i)
        paint (*missing, goneSpan);

    CHECK (phazite::countFileIdentityAsks() == asked);

    setSong (context, nullptr);
}

TEST_CASE ("A clip's waveform opens its file in the background, never in a paint, and shows once it is open")
{
    // The threading audit, 2026-11-20: the waveform gave JUCE's thumbnail the clip's file as a source inside a paint, which
    // opened it and read its header there (and asked the disk whether it was there and when it was written), so that the
    // first paint of a project, on a share or a synced folder, waited for every audio clip's file in view.
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Waves", error);
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    setSong (context, &song);

    const auto track = phazite::getTrackIDs (song).front();
    const auto clips =
        phazite::importFiles (context,
                              { phazite::test::writeSound (temp.folder.getChildFile ("Slow.wav"), 1.0, 220.0, 0.9f).getFullPathName(),
                                phazite::test::writeSound (temp.folder.getChildFile ("Other.wav"), 1.0, 220.0, 0.9f).getFullPathName() },
                              track, phazite::BeatPosition());
    REQUIRE (clips.size() == 2);

    // Their files asked about as a plan asks, so that what is known of them doesn't change while they show (a file found
    // otherwise than it was known is opened again).
    for (const auto clip : clips)
        phazite::askFileIdentity (phazite::getClipFile (song, clip));

    // Each open waits until the test lets it go, as a drive that is slow to wake. Where a reader is made, the thread is
    // counted (ClipWaveforms::countFiles()).
    const auto before = waveforms.countFiles();
    const auto opensOnMessageThread = [&waveforms, &before]
    { return waveforms.countFiles().opensOnMessageThread - before.opensOnMessageThread; };
    std::atomic<int> held { 0 };
    juce::WaitableEvent letGo { true };
    waveforms.setBeforeFileOpens (
        [&] (const juce::File&)
        {
            ++held;
            letGo.wait (phazite::test::hangTimeout);
        });
    const juce::ScopeGuard noLongerHeld { [&waveforms, &letGo]
                                          {
                                              waveforms.setBeforeFileOpens ({});
                                              letGo.signal();
                                          } };

    auto loads = 0;
    auto waveform = waveforms.makeWaveform (context, clips[0], [&loads] { ++loads; });
    REQUIRE (waveform != nullptr);
    const phazite::BeatRange span { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (2.0) };
    const auto lit = [&] { return countLit (paint (*waveform, span), 0, 400); };

    // A paint opens nothing on the message thread, and draws no waveform while the file is being opened, however often.
    CHECK (lit() == 0);
    REQUIRE (opensOnMessageThread() == 0);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held == 1; }));

    for (int i = 0; i < 10; ++i)
        CHECK (lit() == 0);

    CHECK (held == 1);

    // Once it is open, the waveform is told to paint again, and shows the file.
    letGo.signal();
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return lit() > 400 * 40; }));
    CHECK (loads > 0);
    CHECK (opensOnMessageThread() == 0);

    // A waveform that goes while its file is being opened takes nothing: the file opened is let go where it was opened.
    letGo.reset();
    auto gone = waveforms.makeWaveform (context, clips[1], {});
    REQUIRE (gone != nullptr);
    paint (*gone, span);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held == 2; }));
    gone.reset();
    letGo.signal();

    // Another waveform of that file opens it again and shows it.
    auto again = waveforms.makeWaveform (context, clips[1], {});
    REQUIRE (again != nullptr);
    paint (*again, span);
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return countLit (paint (*again, span), 0, 400) > 400 * 40; }));
    CHECK (opensOnMessageThread() == 0);

    setSong (context, nullptr);
}

TEST_CASE ("A clip's waveform lets its file go once its levels are read, and one of a file whose levels are kept opens nothing")
{
    // The review of the threading audit's fix, 2026-11-20: a thumbnail given a reader keeps it, so each waveform kept its file
    // open for as long as it lived, one open file for each audio clip that had come into view, past the files a process may
    // have open. Once its levels are read, the waveform keeps them without the file; and a clip of a file whose levels are
    // kept draws them without opening it: in its first paint where the file is known on the disk (a copy, a split, Undo),
    // else once its hash is worked out.
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Waves", error);
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    setSong (context, &song);

    const auto track = phazite::getTrackIDs (song).front();
    juce::StringArray paths;

    for (int i = 0; i < 14; ++i)
        paths.add (phazite::test::writeSound (temp.folder.getChildFile ("Sound " + juce::String (i) + ".wav"), 1.0, 220.0, 0.9f)
                       .getFullPathName());

    const auto clips = phazite::importFiles (context, paths, track, phazite::BeatPosition());
    REQUIRE (clips.size() == 14);

    // The first file known on the disk, as a plan asks; the second not.
    phazite::askFileIdentity (phazite::getClipFile (song, clips[0]));
    const auto before = waveforms.countFiles();
    const auto opened = [&waveforms, &before] { return waveforms.countFiles().opens - before.opens; };
    const auto readersAlive = [&waveforms] { return waveforms.countFiles().readersAlive; };
    const phazite::BeatRange span { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (2.0) };
    const auto litIn = [&span] (phazite::ui::ClipWaveform& waveform) { return countLit (paint (waveform, span), 0, 400); };

    // Read, its file opened once, and let go once every level is in.
    auto first = waveforms.makeWaveform (context, clips[0], {});
    REQUIRE (first != nullptr);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return litIn (*first) > 400 * 40; }));
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return readersAlive() == before.readersAlive; }));
    CHECK (opened() == 1);
    CHECK (litIn (*first) > 400 * 40); // its levels kept

    // Another clip of the file, known on the disk: its levels in its first paint, nothing opened.
    auto copy = waveforms.makeWaveform (context, clips[0], {});
    REQUIRE (copy != nullptr);
    CHECK (litIn (*copy) > 400 * 40);
    phazite::test::dispatchPendingMessages();
    CHECK (opened() == 1);
    CHECK (readersAlive() == before.readersAlive);

    // A file not known on the disk: read once; another of its clips takes its levels from the cache once its hash is worked
    // out, nothing opened.
    auto second = waveforms.makeWaveform (context, clips[1], {});
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return litIn (*second) > 400 * 40; }));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return readersAlive() == before.readersAlive; }));
    CHECK (opened() == 2);
    auto secondCopy = waveforms.makeWaveform (context, clips[1], {});
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return litIn (*secondCopy) > 400 * 40; }));
    CHECK (opened() == 2);
    CHECK (readersAlive() == before.readersAlive);

    // Many waveforms of many files: none keeps a reader once its levels are in.
    std::vector<std::unique_ptr<phazite::ui::ClipWaveform>> many;

    for (size_t i = 2; i < clips.size(); ++i)
        many.push_back (waveforms.makeWaveform (context, clips[i], {}));

    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return std::all_of (many.begin(), many.end(), [&] (const auto& waveform) { return litIn (*waveform) > 400 * 40; }); }));
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return readersAlive() == before.readersAlive; }));
    CHECK (opened() == 14);

    setSong (context, nullptr);
}
TEST_CASE ("A clip that doesn't follow the tempo draws its sound where it plays it, across the song's tempo changes")
{
    // Known bug 16 until 2026-11-11: such a clip plays the song's seconds, which a change of tempo puts at other beats, but its
    // waveform was spread over the clip as if the tempo held, its sound drawn away from where it plays.
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Waves", error);
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    setSong (context, &song);

    // Three seconds of silence but for a burst at a second and a half, at its own speed, under 120 BPM for a beat and then 60.
    const auto file = writeBurst (temp.folder.getChildFile ("Burst.wav"), 3.0, 1.45, 1.55);
    const auto track = phazite::getTrackIDs (song).front();
    const auto clips = phazite::importFiles (context, { file.getFullPathName() }, track, phazite::BeatPosition());
    REQUIRE (clips.size() == 1);
    phazite::setClipFollowsTempo (song, clips[0], false);
    phazite::addTempoChange (song, phazite::BeatPosition::fromBeats (1.0), 60.0);
    REQUIRE_FALSE (phazite::followsTempoChanges (song, clips[0]));

    // Painted as the playlist paints a clip, over all of it.
    constexpr int width = 400, height = 40;
    auto waveform = waveforms.makeWaveform (context, clips[0], {});
    REQUIRE (waveform != nullptr);
    const auto paintAll = [&waveform]
    {
        juce::Image image (juce::Image::ARGB, width, height, true);
        juce::Graphics g (image);
        g.setColour (juce::Colours::white);
        waveform->paint (g, { 0, 0, width, height }, width);
        return image;
    };

    // The columns where the clip plays the burst's middle and the last of it, as the model places them.
    const auto range = phazite::getClipRange (song, clips[0]);
    const auto columnPlaying = [&] (double fileSeconds)
    {
        for (int x = 0; x < width; ++x)
            if (const auto beat = range.getStart() + phazite::BeatDuration::fromBeats (range.getLength().inBeats() * (x + 0.5) / width);
                phazite::getFileTimeAt (song, clips[0], beat) >= fileSeconds)
                return x;

        return -1;
    };

    const auto expected = columnPlaying (1.5), last = columnPlaying (1.55) - 1;
    REQUIRE (expected > 0);
    REQUIRE (last > expected);

    // Where it draws the burst: the middle of the columns it lights more than a few pixels tall.
    const auto burstAt = [] (const juce::Image& image)
    {
        auto weighed = 0.0, total = 0.0;

        for (int x = 0; x < image.getWidth(); ++x)
            if (const auto lit = countLit (image, x, x + 1); lit > height / 4)
            {
                weighed += (x + 0.5) * lit;
                total += lit;
            }

        return total > 0.0 ? weighed / total : -1.0;
    };

    // JUCE's thumbnail reads the file's levels in pieces from its start, here a second and a half of it at a time, and each
    // is drawn as it comes: the burst straddles the first two, so its start can show before its end (CI's windows-debug
    // measured it half drawn, 2026-11-12). Once the column that plays the last of it lights, all of it is drawn.
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return countLit (paintAll(), last, last + 1) > height / 4; }));
    CAPTURE (expected);
    CHECK (std::abs (burstAt (paintAll()) - (expected + 0.5)) <= 2.0);

    setSong (context, nullptr);
}

TEST_CASE ("A clip's waveform says whether it would draw as it drew last: not once the tempo moves its sound along the beats")
{
    // A picture of the clip (the playlist's) keeps its waveform exactly while it would draw the same: a tempo change after the clip moves
    // none of its sound, one in it moves all that follows.
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Waves", error);
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    setSong (context, &song);

    const auto file = writeBurst (temp.folder.getChildFile ("Burst.wav"), 3.0, 1.45, 1.55);
    const auto track = phazite::getTrackIDs (song).front();
    const auto clips = phazite::importFiles (context, { file.getFullPathName() }, track, phazite::BeatPosition());
    REQUIRE (clips.size() == 1);
    phazite::setClipFollowsTempo (song, clips[0], false);
    phazite::addTempoChange (song, phazite::BeatPosition::fromBeats (1.0), 60.0);

    constexpr int width = 400, height = 40;
    auto waveform = waveforms.makeWaveform (context, clips[0], {});
    REQUIRE (waveform != nullptr);
    CHECK (waveform->readClip()); // nothing drawn yet

    const auto paintAll = [&waveform]
    {
        juce::Image image (juce::Image::ARGB, width, height, true);
        juce::Graphics g (image);
        g.setColour (juce::Colours::white);
        waveform->paint (g, { 0, 0, width, height }, width);
        return image;
    };

    // All of its levels read, which JUCE's thumbnail reads a second and a half of the file at a time: the column that plays
    // the last of the burst lit (the test above says more), and drawn.
    const auto range = phazite::getClipRange (song, clips[0]);
    auto last = -1;

    for (int x = 0; x < width && last < 0; ++x)
        if (const auto beat = range.getStart() + phazite::BeatDuration::fromBeats (range.getLength().inBeats() * (x + 0.5) / width);
            phazite::getFileTimeAt (song, clips[0], beat) >= 1.55)
            last = x - 1;

    REQUIRE (last > 0);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return countLit (paintAll(), last, last + 1) > height / 4; }));
    paintAll();
    CHECK_FALSE (waveform->readClip());

    phazite::addTempoChange (song, phazite::BeatPosition::fromBeats (40.0), 140.0);
    CHECK_FALSE (waveform->readClip());

    phazite::setTempoAt (song, phazite::BeatPosition::fromBeats (1.0), 90.0);
    CHECK (waveform->readClip());
    paintAll();
    CHECK_FALSE (waveform->readClip());

    setSong (context, nullptr);
}

TEST_CASE ("A clip's waveform draws the same at every part of a pixel the playlist moves it by")
{
    // The owner, 2026-11-09: near the lo-fi example's end, the rain sample's waveform blinked. The view's left edge was
    // crossing its clip, which the playlist then paints afresh at each frame while the song glides under the playhead by
    // parts of a pixel (TimelineEditor::setSubPixel()). JUCE's Direct2D renderer drew the waveform's columns, a list of
    // rectangles a pixel wide, sharp at most of those parts and soft at some, as their edges' rounding fell: about one frame
    // in four looked fainter. On Linux, JUCE's software renderer draws the same at every part, before and after the fix.
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Waves", error);
    REQUIRE (project != nullptr);
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    setSong (context, &project->getSong());

    // Two seconds of a quiet tone, as thin a waveform as the rain's.
    const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Rain.wav"), 2.0, 220.0, 0.05f);
    const auto track = phazite::getTrackIDs (project->getSong()).front();
    const auto clips = phazite::importFiles (context, { file.getFullPathName() }, track, phazite::BeatPosition());
    REQUIRE (clips.size() == 1);
    auto waveform = waveforms.makeWaveform (context, clips[0], {});
    REQUIRE (waveform != nullptr);

    // Painted as the playlist paints a clip: the lanes placed in the window, moved by a part of a pixel, and the clip in them,
    // across x = 512, where a column's edges round differently either side.
    const auto paintAt = [&waveform] (float part)
    {
        juce::Image image (juce::Image::ARGB, 1100, 40, true);
        juce::Graphics g (image);
        g.setOrigin ({ 3, 0 });
        g.addTransform (juce::AffineTransform::translation (-part, 0.0f));
        g.setOrigin ({ 487, 0 });
        g.setColour (juce::Colours::white);
        waveform->paint (g, { 0, 0, 400, 40 }, 400);
        return image;
    };

    const auto drawn = [] (const juce::Image& image)
    {
        const juce::Image::BitmapData data (image, juce::Image::BitmapData::readOnly);
        auto total = 0.0;

        for (int y = 0; y < data.height; ++y)
            for (int x = 0; x < data.width; ++x)
                total += data.getPixelColour (x, y).getFloatAlpha();

        return total;
    };

    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return countLit (paintAt (0.0f), 490, 890) > 400; }));
    phazite::test::dispatchPendingMessages(); // every level loaded

    // Two seconds across 400 pixels is closer than the levels: the samples read first, which it draws from then.
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            paintAt (0.0f);
            return ! waveform->isReadingSamples();
        }));

    // How much it draws in all is the same at every part of a pixel.
    const auto whole = drawn (paintAt (0.0f));
    juce::Random random (7);
    juce::String report;
    auto most = 0.0;

    for (int i = 0; i < 48; ++i)
    {
        const auto part = random.nextFloat();
        const auto total = drawn (paintAt (part));
        report << juce::String (part, 4) << ": " << juce::String (total, 1) << "\n";
        most = std::max (most, std::abs (total - whole));
    }

    CAPTURE (whole);
    CAPTURE (report.toStdString());
    CHECK (whole > 400.0);
    CHECK (most < whole * 0.002);

    setSong (context, nullptr);
}

TEST_CASE ("A clip's waveform zoomed in closer than its levels draws its file's samples, read on a thread of their own, and its "
           "levels' steps until then")
{
    // Known bug 224: where a pixel was fewer than the 256 samples of a level, a waveform drew a step a level wide.
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Waves", error);
    REQUIRE (project != nullptr);
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    setSong (context, &project->getSong());

    // A second of a loud tone, two beats at 120 BPM: a period of 200 samples.
    const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 1.0, 220.5, 0.9f);
    const auto track = phazite::getTrackIDs (project->getSong()).front();
    const auto clips = phazite::importFiles (context, { file.getFullPathName() }, track, phazite::BeatPosition());
    REQUIRE (clips.size() == 1);
    auto loads = 0;
    auto waveform = waveforms.makeWaveform (context, clips[0], [&loads] { ++loads; });
    REQUIRE (waveform != nullptr);

    // Its levels in, painted far out: no samples read.
    const phazite::BeatRange all { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (8.0) };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return countLit (paint (*waveform, all), 0, 100) > 100 * 20; }));
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (waveform->isReadingSamples());
    const auto before = waveforms.countFiles();

    // A hundred samples across 400 pixels, four a sample, from half a second in. The highest point of each column the
    // waveform lit: a level's step is flat across all of them, the samples a sine across two periods.
    constexpr double samplesAcross = 100.0, samplesPerBeat = 22050.0;
    const phazite::BeatRange close { phazite::BeatPosition::fromBeats (1.0),
                                     phazite::BeatPosition::fromBeats (1.0 + samplesAcross / samplesPerBeat) };
    const auto tops = [] (const juce::Image& image)
    {
        std::set<int> found;

        for (int x = 0; x < image.getWidth(); ++x)
            for (int y = 0; y < image.getHeight(); ++y)
                if (image.getPixelAt (x, y).getAlpha() > 128)
                {
                    found.insert (y);
                    break;
                }

        return found.size();
    };

    // Until they are read, the steps; the read never on the message thread.
    CHECK (tops (paint (*waveform, close)) <= 2);
    CHECK (waveform->isReadingSamples());
    const auto loadsBefore = loads;
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! waveform->isReadingSamples(); }));
    CHECK (loads > loadsBefore); // told to paint again
    const auto after = waveforms.countFiles();
    CHECK (after.sampleReads == before.sampleReads + 1);
    CHECK (after.opensOnMessageThread == before.opensOnMessageThread);
    CHECK (after.sampleReadersAlive == 0); // the file closed after the read
    CHECK (after.opens == before.opens);   // and its levels not read again

    // Then the samples: a line through them, its height changing along it.
    CHECK (tops (paint (*waveform, close)) > 20);

    // Scrolled on within what was read (a view's width either side), nothing read again while it is more than half a view's
    // width from what was read's edge; nearer, the stretch ahead is read before the view gets there, the samples read drawn
    // meanwhile, not the steps.
    const auto shifted = phazite::BeatDuration::fromBeats (samplesAcross * 0.4 / samplesPerBeat);
    paint (*waveform, { close.getStart() + shifted, close.getEnd() + shifted });
    CHECK_FALSE (waveform->isReadingSamples());
    const auto ahead = phazite::BeatDuration::fromBeats (samplesAcross * 0.6 / samplesPerBeat);
    CHECK (tops (paint (*waveform, { close.getStart() + ahead, close.getEnd() + ahead })) > 20);
    CHECK (waveform->isReadingSamples());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! waveform->isReadingSamples(); }));
    CHECK (tops (paint (*waveform, { close.getStart() + ahead, close.getEnd() + ahead })) > 20);

    // Zoomed out a little, closer than the levels still (64 samples a pixel): columns from the lowest sample under each to the
    // highest, read again for the wider stretch.
    const phazite::BeatRange wider { phazite::BeatPosition::fromBeats (1.0),
                                     phazite::BeatPosition::fromBeats (1.0 + 400.0 * 64.0 / samplesPerBeat) };
    paint (*waveform, wider);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! waveform->isReadingSamples(); }));
    CHECK (waveforms.countFiles().sampleReads == before.sampleReads + 3);
    const auto columnsWithAudio = (int) ((44100.0 - samplesPerBeat) / 64.0); // the file ends before the stretch does
    CHECK (countLit (paint (*waveform, wider), 0, columnsWithAudio) > columnsWithAudio * 20);
    CHECK (countLit (paint (*waveform, wider), columnsWithAudio + 2, 400) == 0);

    // Further out than the levels, nothing is read.
    paint (*waveform, all);
    CHECK_FALSE (waveform->isReadingSamples());
    CHECK (waveforms.countFiles().sampleReads == before.sampleReads + 3);

    setSong (context, nullptr);
}

TEST_CASE ("A read of a waveform's samples for a stretch scrolled away is dropped, not waited for, and the stretch in view read")
{
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Waves", error);
    REQUIRE (project != nullptr);
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    setSong (context, &project->getSong());

    const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 4.0, 220.5, 0.9f);
    const auto track = phazite::getTrackIDs (project->getSong()).front();
    const auto clips = phazite::importFiles (context, { file.getFullPathName() }, track, phazite::BeatPosition());
    REQUIRE (clips.size() == 1);
    auto waveform = waveforms.makeWaveform (context, clips[0], {});
    const phazite::BeatRange all { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (8.0) };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return countLit (paint (*waveform, all), 0, 400) > 400 * 20; }));
    phazite::test::dispatchPendingMessages();

    // Each read waits until the test lets it go, as a drive that is slow to wake.
    std::atomic<int> held { 0 };
    juce::WaitableEvent letGo { true };
    waveforms.setBeforeSamplesRead (
        [&] (const juce::File&)
        {
            ++held;
            letGo.wait (phazite::test::hangTimeout);
        });
    const juce::ScopeGuard noLongerHeld { [&waveforms, &letGo]
                                          {
                                              waveforms.setBeforeSamplesRead ({});
                                              letGo.signal();
                                          } };

    // Close in at beat 1, held; then at beat 6: the paint doesn't wait, and the read for beat 1 is dropped.
    const auto at = [] (double beat)
    { return phazite::BeatRange { phazite::BeatPosition::fromBeats (beat), phazite::BeatPosition::fromBeats (beat + 0.01) }; };
    paint (*waveform, at (1.0));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held == 1; }));
    paint (*waveform, at (6.0));
    CHECK (waveform->isReadingSamples());
    letGo.signal();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! waveform->isReadingSamples(); }));
    CHECK (held == 2);
    CHECK (waveforms.countFiles().sampleReads == 1); // the dropped read stopped before it opened the file

    // Beat 6 is drawn from its samples now: painted again, nothing more to read.
    paint (*waveform, at (6.0));
    CHECK_FALSE (waveform->isReadingSamples());

    setSong (context, nullptr);
}

TEST_CASE ("A clip's waveform zoomed in over its file's start or its end reads the samples there once, and draws them")
{
    // The review of the samples drawn close in, 2026-12-17: where the file's start is in view, its first pixel plays a time
    // a little before it, and the samples read from the file's start never covered it: each paint dropped the read and began
    // another, for ever, and the samples never drew.
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Waves", error);
    REQUIRE (project != nullptr);
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    setSong (context, &project->getSong());

    const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 1.0, 220.5, 0.9f);
    const auto track = phazite::getTrackIDs (project->getSong()).front();
    const auto clips = phazite::importFiles (context, { file.getFullPathName() }, track, phazite::BeatPosition());
    REQUIRE (clips.size() == 1);
    auto waveform = waveforms.makeWaveform (context, clips[0], {});
    REQUIRE (waveform != nullptr);
    const phazite::BeatRange all { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (8.0) };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return countLit (paint (*waveform, all), 0, 100) > 100 * 20; }));
    phazite::test::dispatchPendingMessages();

    // A hundred samples across 400 pixels, from a few samples before the file's start, and to a few past its end.
    constexpr double samplesPerBeat = 22050.0, fileSamples = 44100.0;
    const auto at = [] (double sample) { return phazite::BeatPosition::fromBeats (sample / samplesPerBeat); };

    for (const auto& [where, span] : { std::pair { "the start", phazite::BeatRange { at (-7.3), at (92.7) } },
                                       std::pair { "the end", phazite::BeatRange { at (fileSamples - 92.7), at (fileSamples + 7.3) } } })
    {
        CAPTURE (where);
        const auto reads = waveforms.countFiles().sampleReads;
        paint (*waveform, span);
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [&]
            {
                paint (*waveform, span);
                return ! waveform->isReadingSamples();
            }));

        for (int again = 0; again < 5; ++again)
        {
            paint (*waveform, span);
            phazite::test::dispatchPendingMessages();
        }

        CHECK_FALSE (waveform->isReadingSamples());
        CHECK (waveforms.countFiles().sampleReads == reads + 1);
        CHECK (countTops (paint (*waveform, span)) > 20);
    }

    setSong (context, nullptr);
}
