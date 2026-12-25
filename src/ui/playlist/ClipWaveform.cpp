// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ClipWaveform.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/base/BackgroundJobs.h"
#include "model/engine/AudioFiles.h"
#include "ui/theme/DesignTokens.h"

#include <juce_audio_utils/juce_audio_utils.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace
{
    constexpr int samplesPerLevel = 256; // how many of a file's samples each level the cache keeps sums up

    // A level's height as JUCE's thumbnail draws it: a sample at full scale is a level of 127 of 256, so that the samples
    // drawn close in meet the levels drawn further out.
    constexpr float levelScale = 127.0f / 256.0f;

    // Close in, the samples read for each pixel: blocks of at most an eighth of a pixel's samples, each its lowest and highest
    // sample, which a pixel draws the lowest and highest of; read again once a block is more than a quarter of a pixel's.
    constexpr double blocksPerPixel = 8.0, coarsestBlocksPerPixel = 4.0;
    constexpr int samplesPerRead = 65536; // a slice of the file read at a time, between which a read that isn't wanted stops

    // The largest power of two no greater than a number of samples, and at least 1.
    int getBlockFor (double samples)
    {
        auto block = 1;

        while (block * 2 <= samples && block < samplesPerLevel)
            block *= 2;

        return block;
    }
} // namespace

// What the tests count of the files the waveforms open, and what they run before one is opened: shared with the threads that
// open them and the readers made, which can outlive the waveforms and their levels.
struct ClipWaveforms::Shared
{
    std::mutex beforeOpenLock;
    std::function<void (const juce::File&)> beforeOpen, beforeSamples;
    std::atomic<int> opens { 0 }, opensOnMessageThread { 0 }, readersAlive { 0 }, sampleReads { 0 }, sampleReadersAlive { 0 },
        drawings { 0 };

    std::function<void (const juce::File&)> getBeforeOpen()
    {
        const std::scoped_lock held (beforeOpenLock);
        return beforeOpen;
    }

    std::function<void (const juce::File&)> getBeforeSamples()
    {
        const std::scoped_lock held (beforeOpenLock);
        return beforeSamples;
    }
};

// The levels of every file a waveform has drawn, by the file and when it last changed, kept in memory while any waveform is
// alive (the 200 most recently used): in its first paint where the file's identity on the disk is known, else once its
// hash is worked out. Read on a thread of its own; and the files' hashes worked out and the files opened for the waveforms
// on threads of their own, never in a paint, where an open waited for the drive (a share, a synced folder).
struct ClipWaveforms::Levels
{
    explicit Levels (std::shared_ptr<Shared> counts)
        : shared (std::move (counts))
    {
    }

    juce::AudioThumbnailCache cache { 200 };

    // The hashes whose levels the waveforms put into the cache, with their files' sample rates, which the openings ask (any
    // thread): one of them is taken from the cache, the file not opened. The cache lets the oldest go, so a hash found here may
    // miss there: it is forgotten, and the file opened.
    struct Stored
    {
        std::mutex lock;
        std::map<juce::int64, double> rates;

        bool contains (juce::int64 hash)
        {
            const std::scoped_lock held (lock);
            return rates.count (hash) > 0;
        }

        double getRate (juce::int64 hash)
        {
            const std::scoped_lock held (lock);
            const auto found = rates.find (hash);
            return found != rates.end() ? found->second : 0.0;
        }
    };

    const std::shared_ptr<Stored> stored = std::make_shared<Stored>();
    const std::shared_ptr<Shared> shared;

    // The hash last worked out for a file, by the file and its identity on the disk as it was known
    // (findKnownFileIdentity()), which a paint may ask: a file written again has another identity. Message thread.
    std::map<juce::String, juce::int64> hashesByIdentity;

    static juce::String getKey (const juce::File& file, const juce::String& identity) { return file.getFullPathName() + "\n" + identity; }

    void remember (juce::int64 hash, double sampleRate, const juce::File& file, const juce::String& identity)
    {
        {
            const std::scoped_lock held (stored->lock);
            stored->rates[hash] = sampleRate;
        }

        if (identity.isNotEmpty())
            hashesByIdentity[getKey (file, identity)] = hash;
    }

    void forget (juce::int64 hash)
    {
        {
            const std::scoped_lock held (stored->lock);
            stored->rates.erase (hash);
        }

        std::erase_if (hashesByIdentity, [hash] (const auto& entry) { return entry.second == hash; });
    }

    // A file's reader, counted as it is made and as it goes: the format's own, read whole through JUCE's reader of a part of
    // another.
    class CountedReader final : public juce::AudioSubsectionReader
    {
    public:
        CountedReader (juce::AudioFormatReader* reader, std::shared_ptr<Shared> counts, std::atomic<int>& alive)
            : juce::AudioSubsectionReader (reader, 0, reader->lengthInSamples, true),
              counted (std::move (counts)),
              readers (alive)
        {
            ++readers;
        }

        ~CountedReader() override { --readers; }

    private:
        const std::shared_ptr<Shared> counted; // which holds what it counts in
        std::atomic<int>& readers;
    };

    // The places a waveform opens a file, for its levels and for the samples of a stretch of it: none if it isn't sound. Each
    // opening counted once its reader is, so that what sees it and no reader alive (the tests' waits) sees one read to its
    // end, never one that has yet to begin. Any thread.
    static std::unique_ptr<juce::AudioFormatReader> openReader (const juce::File& file, const std::shared_ptr<Shared>& counts)
    {
        auto reader = open (file, counts, counts->readersAlive);
        ++counts->opens;
        return reader;
    }

    static std::unique_ptr<juce::AudioFormatReader> openSampleReader (const juce::File& file, const std::shared_ptr<Shared>& counts)
    {
        auto reader = open (file, counts, counts->sampleReadersAlive);
        ++counts->sampleReads;
        return reader;
    }

    static std::unique_ptr<juce::AudioFormatReader> open (const juce::File& file, const std::shared_ptr<Shared>& counts,
                                                          std::atomic<int>& alive)
    {
        if (juce::MessageManager::existsAndIsCurrentThread())
            ++counts->opensOnMessageThread;

        if (auto reader = makeAudioReader (file))
            return std::make_unique<CountedReader> (reader.release(), counts, alive);

        return {};
    }

    BackgroundJobs openings { "Phazite waveform files", 2, juce::Thread::Priority::normal };
    BackgroundJobs sampleReads { "Phazite waveform samples", 1, juce::Thread::Priority::normal }; // drawn close in

    // As the last waveform goes (the project closes): its thread stopped first, however long the slice of a file it reads
    // takes, a read of 65,536 of a file's samples at most, through a reader already open: JUCE's own stop, as the cache
    // goes, ends a thread that hasn't stopped within 2 s by force, which can leave a lock it held held for ever. Then
    // the reads of samples and the openings (its members, which go after this) drop those that wait and wait for those that
    // run, a read of samples stopping at its next slice, an opening the open of a file and the read of its header, however
    // long the drive takes. JUCE workaround W1 (docs/juce-workarounds.md).
    ~Levels() { cache.getTimeSliceThread().stopThread (-1); }

    JUCE_DECLARE_NON_COPYABLE (Levels)
};

//==============================================================================
// The samples of a stretch of a file, read for a waveform drawn closer than its levels: of each channel, the lowest and
// highest sample of every block of so many, from a sample of the file on (one sample a block, close enough in).
struct ClipWaveforms::Samples
{
    juce::int64 start = 0, end = 0; // the file's samples they cover, from start to before end
    juce::int64 fileLength = 0;     // and how many the file has: they cover all after it too
    int block = 1;                  // samples a block
    std::vector<std::vector<juce::Range<float>>> channels;

    bool covers (juce::int64 first, juce::int64 last) const noexcept { return first >= start && (last <= end || end >= fileLength); }

    // A channel's lowest and highest sample from one sample of the file to before another, by the blocks across them.
    juce::Range<float> getRange (size_t channel, double from, double to) const
    {
        const auto& blocks = channels[channel];
        const auto first = std::max ((juce::int64) 0, (juce::int64) std::floor ((from - (double) start) / block));
        const auto last = std::min ((juce::int64) blocks.size(), (juce::int64) std::ceil ((to - (double) start) / block));
        auto range = first < last ? blocks[(size_t) first] : juce::Range<float>();

        for (auto i = first + 1; i < last; ++i)
            range = range.getUnionWith (blocks[(size_t) i]);

        return range;
    }
};

//==============================================================================
class ClipWaveforms::Waveform final : public ClipWaveform,
                                      private juce::ChangeListener,
                                      private FileIdentityListener
{
public:
    Waveform (std::shared_ptr<Levels> kept, ProjectContext& c, ClipID id, std::function<void()> onLoaded)
        : levels (std::move (kept)),
          context (c),
          clipID (id),
          loaded (std::move (onLoaded)),
          info (getClipWaveformInfo (context, clipID))
    {
        addFileIdentityListener (*this);
    }

    ~Waveform() override
    {
        removeFileIdentityListener (*this);
        forgetOpening();
        forgetSamples();

        if (thumbnail != nullptr)
            thumbnail->removeChangeListener (this);
    }

    void paint (juce::Graphics& g, juce::Rectangle<int> area, int width) override
    {
        // The clip's width spans its beats.
        if (! area.intersects (g.getClipBounds()))
            return;

        if (info.has_value())
            draw (g, area, *info, { info->beats, 0, width, true });
    }

    void paintSpan (juce::Graphics& g, juce::Rectangle<int> area, BeatRange span) override
    {
        if (! area.intersects (g.getClipBounds()))
            return;

        if (info.has_value())
            draw (g, area, *info, { span, area.getX(), area.getWidth(), false });
    }

    // What it drew, and the samples it read to draw close in, which it reads again as it next draws close in.
    void forgetDrawing() override
    {
        mask = {};
        forgetSamples();
    }

    bool isReadingSamples() const override { return reading != nullptr; }

    bool readClip() override
    {
        // Drawn otherwise unless a mask is drawn of the file it shows, the same stretches over its area as the clip plays now.
        info = getClipWaveformInfo (context, clipID);

        if (! mask.image.isValid() || thumbnail == nullptr || ! info.has_value() || info->file != shownFile)
            return true;

        auto span = mask.span;

        if (span.followsClip)
            span.beats = info->beats;

        return ! mask.shows (mask.area, mask.scale, findStretches (*info, mask.area, span), levelsChanged);
    }

private:
    const std::shared_ptr<Levels> levels; // before the thumbnail, which keeps its levels in their cache
    ProjectContext& context;
    const ClipID clipID;
    std::function<void()> loaded;         // called as more of the levels load
    std::optional<ClipWaveformInfo> info; // what it draws of the clip, as read last (readClip()): none for what isn't an audio clip
    std::unique_ptr<juce::AudioThumbnail> thumbnail;
    juce::File shownFile;       // what it shows
    juce::String shownIdentity; // and the file's identity on the disk as it was known then (empty if it wasn't)
    double sampleRate = 0.0;    // the file's, once known (from its reader, or with its levels in the cache)
    int levelsChanged = 0;      // how often what it draws from changed: more levels read, another file's, samples read

    // Drawn closer than its levels: the samples of the stretch of its file in view and as much either side, once read, and the
    // read it waits for, if any, which it drops for another (the view scrolled away) and the read stops then, unwaited for.
    struct Reading
    {
        std::atomic<bool> wanted { true };
        Waveform* waveform = nullptr;
        juce::int64 start = 0, end = 0;
        int block = 1;
    };

    std::shared_ptr<const Samples> samples;
    std::shared_ptr<Reading> reading;
    bool samplesUnreadable = false; // its file opened for none (gone since): its levels, until it shows another file

    // A file being opened for it in the background (open()): whether it still wants what the open makes, which the job
    // reads; and the waveform to take it, on the message thread, until it goes or wants another file.
    struct Opening
    {
        std::atomic<bool> wanted { true };
        Waveform* waveform = nullptr;
    };

    // What an open made: the hash that JUCE's own source of a file gives it, which the cache keeps the levels by; whether
    // the cache has them, so that the file wasn't opened; else the file's reader (none if it isn't there or isn't sound).
    struct Opened
    {
        juce::int64 hash = 0;
        bool cached = false;
        std::unique_ptr<juce::AudioFormatReader> reader;
    };

    std::shared_ptr<Opening> opening; // the open it waits for, if any

    // While the thumbnail reads the levels from a reader of the file: the hash they go into the cache by, and how many
    // samples the file has.
    std::optional<juce::int64> readingHash;
    juce::int64 readingLength = 0;

    // Where the song's beats are across a waveform: the first of them at a left edge, the last as far on as its width. The
    // clip's own (paint(), which follow the clip), or a stretch of the song a view gives (paintSpan()).
    struct Span
    {
        BeatRange beats;
        int left = 0, width = 1;
        bool followsClip = false;

        BeatPosition beatAt (int x) const
        {
            return beats.getStart() + BeatDuration::fromBeats (beats.getLength().inBeats() * (x - left) / std::max (1, width));
        }
    };

    // A stretch of the file that plays straight, where it is drawn: the file's times at its left and its right (the later
    // one at its left while the clip plays backwards), and the clip's gain.
    struct Stretch
    {
        juce::Rectangle<int> area;
        double from = 0.0, to = 0.0;
        float gain = 1.0f;
        bool backwards = false;

        bool isSameAs (const Stretch& other) const noexcept
        {
            return area == other.area && juce::exactlyEqual (from, other.from) && juce::exactlyEqual (to, other.to)
                   && juce::exactlyEqual (gain, other.gain) && backwards == other.backwards;
        }
    };

    // The waveform as it was drawn last: a mask over the area it was drawn in and a pixel more all round, see-through,
    // so that its edges stay whole wherever a part of a pixel moves it, at the display's scale; and what it shows.
    struct Mask
    {
        juce::Image image;
        juce::Rectangle<int> area;
        float scale = 0.0f;
        std::vector<Stretch> stretches;
        int levelsChanged = -1;
        Span span; // where the song's beats were across it

        bool shows (juce::Rectangle<int> shownArea, float shownScale, const std::vector<Stretch>& shown, int changes) const
        {
            return image.isValid() && area == shownArea && juce::exactlyEqual (scale, shownScale) && levelsChanged == changes
                   && std::equal (stretches.begin(), stretches.end(), shown.begin(), shown.end(),
                                  [] (const Stretch& a, const Stretch& b) { return a.isSameAs (b); });
        }
    };

    Mask mask;

    // More of the file has been read: what shows it shows it. Every level read, the reader goes (letGoOfReader()). JUCE's
    // levels hold a level for each whole 256 samples, read in blocks of 256 levels: the thumbnail has all it will have
    // once it has a level for each whole 256 of the file's samples.
    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        ++levelsChanged;

        if (hasEveryLevel())
            letGoOfReader();

        if (loaded != nullptr)
            loaded();
    }

    //==============================================================================
    // Where a stretch is drawn closer than the levels (a pixel fewer than a level's samples): the file's samples it covers,
    // and how many a pixel; nothing further out, or before the file's rate is known.
    struct CloseIn
    {
        juce::int64 first = 0, last = 0;
        double samplesPerPixel = 0.0;
    };

    std::optional<CloseIn> findCloseIn (const Stretch& stretch) const
    {
        if (sampleRate <= 0.0 || stretch.area.getWidth() <= 0)
            return {};

        const auto perPixel = (stretch.to - stretch.from) * sampleRate / stretch.area.getWidth();

        if (perPixel >= samplesPerLevel || perPixel <= 0.0)
            return {};

        // Within the file: the first pixel of a stretch at its start plays a time a little before it (the stretch begins on a
        // whole pixel), and none before its first sample can be read.
        auto last = (juce::int64) std::ceil (stretch.to * sampleRate) + 1;

        if (const auto length = thumbnail->getTotalLength(); length > 0.0)
            last = std::min (last, (juce::int64) std::ceil (length * sampleRate));

        return CloseIn { std::max ((juce::int64) 0, (juce::int64) std::floor (stretch.from * sampleRate)), last, perPixel };
    }

    // Whether the samples read draw a stretch close in: they cover it, at least a block a pixel (a sample, where a sample is
    // wider than a pixel).
    bool canDraw (const CloseIn& closeIn) const
    {
        return samples != nullptr && samples->covers (closeIn.first, closeIn.last)
               && (samples->block == 1 || samples->block <= closeIn.samplesPerPixel);
    }

    // The samples the stretches drawn close in want: what they cover and as much again either side, in blocks of an eighth of a
    // pixel's samples; read in the background unless those read, or being read, already cover what they cover and half as
    // much again either side (so that a view scrolling on, as it follows the playhead, has its next samples read before it
    // gets there, those read drawn meanwhile). Nothing close in, the samples go.
    void readSamplesFor (const std::vector<Stretch>& stretches)
    {
        std::optional<CloseIn> wanted;

        for (const auto& stretch : stretches)
            if (const auto closeIn = findCloseIn (stretch))
                wanted = wanted.has_value() ? CloseIn { std::min (wanted->first, closeIn->first), std::max (wanted->last, closeIn->last),
                                                        std::min (wanted->samplesPerPixel, closeIn->samplesPerPixel) }
                                            : *closeIn;

        if (! wanted.has_value())
        {
            forgetSamples();
            return;
        }

        if (samplesUnreadable)
            return;

        const auto margin = (wanted->last - wanted->first) / 2;
        const auto aheadFirst = std::max ((juce::int64) 0, wanted->first - margin), aheadLast = wanted->last + margin;
        const auto fineEnough = [&wanted, aheadFirst, aheadLast] (juce::int64 start, juce::int64 end, bool toFileEnd, int block)
        {
            return aheadFirst >= start && (aheadLast <= end || toFileEnd)
                   && (block == 1 || block <= wanted->samplesPerPixel / coarsestBlocksPerPixel);
        };

        if ((samples != nullptr && fineEnough (samples->start, samples->end, samples->end >= samples->fileLength, samples->block))
            || (reading != nullptr && fineEnough (reading->start, reading->end, false, reading->block)))
            return;

        const auto block = getBlockFor (wanted->samplesPerPixel / blocksPerPixel);
        const auto length = wanted->last - wanted->first;
        forgetReading();
        reading = std::make_shared<Reading>();
        reading->waveform = this;
        reading->start = std::max ((juce::int64) 0, wanted->first - length) / block * block;
        reading->end = wanted->last + length;
        reading->block = block;

        levels->sampleReads.add (
            [file = shownFile, wantedRead = reading, counts = levels->shared] (const BackgroundJobs::ShouldStop& shouldStop)
            {
                if (shouldStop() || ! wantedRead->wanted)
                    return;

                if (const auto before = counts->getBeforeSamples())
                {
                    before (file);

                    if (shouldStop() || ! wantedRead->wanted)
                        return;
                }

                // Opened for this read alone, and closed after it, on this thread: no waveform keeps a reader open
                // (letGoOfReader()).
                auto reader = Levels::openSampleReader (file, counts);

                if (reader == nullptr || reader->numChannels <= 0)
                {
                    juce::MessageManager::callAsync (
                        [wantedRead]
                        {
                            if (wantedRead->waveform != nullptr)
                                wantedRead->waveform->takeSamples (wantedRead, nullptr);
                        });

                    return;
                }

                auto read = std::make_shared<Samples>();
                const auto blockSize = wantedRead->block;
                read->block = blockSize;
                read->start = std::min (wantedRead->start, reader->lengthInSamples);
                read->end = std::min (wantedRead->end, reader->lengthInSamples);
                read->fileLength = reader->lengthInSamples;
                const auto channels = (int) reader->numChannels;
                const auto blocks = (size_t) ((read->end - read->start + blockSize - 1) / blockSize);
                read->channels.assign ((size_t) channels, std::vector<juce::Range<float>> (blocks));
                const auto slice = samplesPerRead / blockSize * blockSize;
                juce::AudioBuffer<float> buffer (channels, slice);

                for (auto from = read->start; from < read->end; from += slice)
                {
                    if (shouldStop() || ! wantedRead->wanted)
                        return; // scrolled away, or the waveform went: what was read goes with the reader

                    const auto count = (int) std::min ((juce::int64) slice, read->end - from);
                    reader->read (&buffer, 0, count, from, true, true);

                    for (int channel = 0; channel < channels; ++channel)
                    {
                        const auto* data = buffer.getReadPointer (channel);
                        auto& out = read->channels[(size_t) channel];

                        for (int i = 0; i < count; i += blockSize)
                            out[(size_t) ((from - read->start + i) / blockSize)] =
                                juce::FloatVectorOperations::findMinAndMax (data + i, std::min (blockSize, count - i));
                    }
                }

                reader = nullptr; // the file closed before the samples are handed over

                juce::MessageManager::callAsync (
                    [wantedRead, done = std::shared_ptr<const Samples> (std::move (read))]
                    {
                        if (wantedRead->waveform != nullptr)
                            wantedRead->waveform->takeSamples (wantedRead, done);
                    });
            });
    }

    void takeSamples (const std::shared_ptr<Reading>& done, std::shared_ptr<const Samples> read)
    {
        if (done != reading)
            return;

        reading = nullptr;
        samplesUnreadable = read == nullptr;
        samples = std::move (read);
        ++levelsChanged; // drawn otherwise now
        mask = {};

        if (loaded != nullptr)
            loaded();
    }

    void forgetReading()
    {
        if (reading != nullptr)
        {
            reading->wanted = false;
            reading->waveform = nullptr;
            reading = nullptr;
        }
    }

    void forgetSamples()
    {
        forgetReading();
        samples = nullptr;
    }

    // Draws a stretch from the samples read, into a mask (drawMask()): each channel in a band of its own, as JUCE's thumbnail
    // draws its levels. A pixel that holds a sample or more is a column from the lowest of them to the highest; where a sample
    // is wider than a pixel, a line goes through them, with a dot on each where they are far enough apart.
    void drawSamples (juce::Graphics& g, const Stretch& stretch, double samplesPerPixel) const
    {
        const auto area = stretch.area;
        const auto firstSample = stretch.from * sampleRate;
        const auto channels = (int) samples->channels.size();

        for (int channel = 0; channel < channels; ++channel)
        {
            const auto y1 = (channel * area.getHeight()) / channels, y2 = ((channel + 1) * area.getHeight()) / channels;
            const auto top = (float) (area.getY() + y1), bottom = (float) (area.getY() + y2), middle = (top + bottom) * 0.5f;
            const auto scale = stretch.gain * (bottom - top) * levelScale;
            const auto yOf = [middle, scale] (float value) { return middle - value * scale; };

            if (samplesPerPixel >= 1.0)
            {
                juce::RectangleList<float> columns;
                columns.ensureStorageAllocated (area.getWidth());

                for (int x = 0; x < area.getWidth(); ++x)
                {
                    const auto from = firstSample + x * samplesPerPixel;
                    const auto range = samples->getRange ((size_t) channel, from, from + samplesPerPixel);

                    // Silent as the levels are, where they keep nothing: under a level's step.
                    if (std::abs (range.getStart()) * 127.0f < 0.5f && std::abs (range.getEnd()) * 127.0f < 0.5f)
                        continue;

                    const auto columnTop = std::max (yOf (range.getEnd()) - 0.3f, top);
                    const auto columnBottom = std::min (yOf (range.getStart()) + 0.3f, bottom);
                    columns.addWithoutMerging ({ (float) (area.getX() + x), columnTop, 1.0f, columnBottom - columnTop });
                }

                g.fillRectList (columns);
                continue;
            }

            // A sample at each of its times, from the one before the stretch to the one after it, a line through them.
            const auto pixelsPerSample = 1.0 / samplesPerPixel;
            const auto first = std::max (samples->start, (juce::int64) std::floor (firstSample) - 1);
            const auto last = std::min (samples->end - 1, (juce::int64) std::ceil (firstSample + area.getWidth() * samplesPerPixel) + 1);
            const auto& values = samples->channels[(size_t) channel];
            juce::Path line;
            std::vector<juce::Point<float>> points;

            for (auto i = first; i <= last; ++i)
            {
                const auto point = juce::Point<float> ((float) (area.getX() + ((double) i - firstSample) * pixelsPerSample),
                                                       juce::jlimit (top, bottom, yOf (values[(size_t) (i - samples->start)].getStart())));

                if (i == first)
                    line.startNewSubPath (point);
                else
                    line.lineTo (point);

                points.push_back (point);
            }

            g.strokePath (line, juce::PathStrokeType (WaveformTint::line));

            if (pixelsPerSample >= WaveformTint::dotSpacing * (1.0 - 1.0e-6)) // at the deepest zoom too, worked out to the same
                for (const auto point : points)
                    g.fillEllipse (juce::Rectangle<float> (WaveformTint::dot * 2.0f, WaveformTint::dot * 2.0f).withCentre (point));
        }
    }

    // Whether the thumbnail, reading from a reader, has every level it will have.
    bool hasEveryLevel() const
    {
        return readingHash.has_value() && thumbnail->getNumSamplesFinished() >= readingLength / samplesPerLevel * samplesPerLevel;
    }

    // A thumbnail given a reader keeps it until it is cleared (it owns it: juce::AudioThumbnail::setReader()), which kept
    // the file open for as long as the waveform lived, one for each waveform, past the files a process may have open.
    // Its levels, every one read, go into the cache (storeThumb(), which JUCE's own thread also does as it finishes),
    // the thumbnail is cleared, which lets the reader go, and they come back from the cache, which is memory. The clear
    // waits for a slice of the cache's thread under way for this thumbnail, which, every level being in, reads nothing.
    // At a zoom finer than a level, JUCE draws from the levels once it has no reader, where it read the file's samples.
    // JUCE workaround W59 (docs/juce-workarounds.md).
    void letGoOfReader()
    {
        const auto hash = *std::exchange (readingHash, std::nullopt);
        levels->cache.storeThumb (*thumbnail, hash);
        thumbnail->clear();
        levels->cache.loadThumb (*thumbnail, hash);
        levels->remember (hash, sampleRate, shownFile, shownIdentity);
    }

    // Its file was found written again in its place, by what asked the disk (the player's next plan): its picture let
    // go, and painted again at once, which opens the file anew in the background (showFile()).
    void fileIdentityChanged (const juce::File& file) override
    {
        if (file != shownFile)
            return;

        mask = {};

        if (loaded != nullptr)
            loaded();
    }

    // Draws the file over the part of an area that it has audio for, given the song beat at each x: over all of the area,
    // not only the part being painted, as a mask kept while what it shows stays the same, filled with the colour set. A
    // strip that repaints, such as under the playhead, draws of the mask and reads nothing again, while an area as wide
    // as the part being painted would read the levels at each paint (docs/archive/performance-audit.md, section 8). JUCE draws a
    // waveform as a list of rectangles a pixel wide, which its Direct2D renderer draws sharp or soft by how the rounding
    // of their edges falls, where a part of a pixel moves them: as the playlist glides the song under the playhead, a clip
    // it paints afresh at each frame (one that the view's edge cuts) blinked fainter about one frame in four (the owner,
    // 2026-11-09). JUCE's software renderer draws the mask the same every time, and moving it moves it whole.
    // JUCE workaround W13 (docs/juce-workarounds.md).
    void draw (juce::Graphics& g, juce::Rectangle<int> area, const ClipWaveformInfo& clip, const Span& span)
    {
        showFile (clip.file);
        const auto stretches = findStretches (clip, area, span);

        if (stretches.empty())
            return;

        readSamplesFor (stretches); // drawn close in: from the samples, once read, and until then from the levels

        const auto scale = g.getInternalContext().getPhysicalPixelScaleFactor();

        if (! mask.shows (area, scale, stretches, levelsChanged))
            drawMask (area, scale, stretches, span);

        // Its alpha filled with the colour set.
        const auto padded = area.expanded (1);
        const auto placed = juce::AffineTransform::scale (1.0f / scale).translated ((float) padded.getX(), (float) padded.getY());
        g.drawImageTransformed (mask.image, placed, true);
    }

    // The stretches of an area that the file plays straight, each over the part of it that the file has audio for: between
    // two of the clip's warp markers (without markers, all of it at once); and for a clip that plays the song's seconds
    // rather than its beats (one that doesn't follow the tempo's changes), between two of the song's tempo changes, and a
    // few pixels at a time where the tempo ramps, as seconds go evenly along beats only where the tempo holds. Spread over
    // the clip as if the tempo held, its sound was drawn away from where it plays (known bug 16 until 2026-11-11).
    std::vector<Stretch> findStretches (const ClipWaveformInfo& clip, juce::Rectangle<int> area, const Span& span) const
    {
        const auto left = span.beatAt (area.getX()).inBeats(), right = span.beatAt (area.getRight()).inBeats();
        const auto xAt = [&area, left, right] (double beat)
        { return area.getX() + juce::roundToInt ((beat - left) / (right - left) * area.getWidth()); };
        std::vector<int> edges { area.getX() };

        if (right > left)
        {
            for (const auto& marker : clip.warpBeats)
                if (const auto beat = marker.inBeats(); beat > left && beat < right)
                    edges.push_back (xAt (beat));

            addTempoEdges (clip, left, right, xAt, edges);
        }

        edges.push_back (area.getRight());
        std::sort (edges.begin(), edges.end());
        std::vector<Stretch> stretches;

        for (size_t i = 0; i + 1 < edges.size(); ++i)
            if (edges[i + 1] > edges[i])
                if (const auto stretch = findStretch (clip, area.withX (edges[i]).withRight (edges[i + 1]), span))
                    stretches.push_back (*stretch);

        return stretches;
    }

    // Where the song's tempo changes between two beats, and every few pixels where it ramps or bends to the next tempo
    // (rather than holding, then stepping, or jumping at once): counted from the area's own coordinates' 0 (the clip's
    // left in the playlist), so that they stay put as the part of the clip in view changes.
    static void addTempoEdges (const ClipWaveformInfo& clip, double left, double right, const std::function<int (double)>& xAt,
                               std::vector<int>& edges)
    {
        constexpr int rampStep = 8; // pixels

        for (const auto& change : clip.tempoChanges)
            if (const auto beat = change.inBeats(); beat > left && beat < right)
                edges.push_back (xAt (beat));

        for (const auto& ramp : clip.tempoRamps)
        {
            const auto from = xAt (std::max (ramp.getStart().inBeats(), left)), to = xAt (std::min (ramp.getEnd().inBeats(), right));

            for (auto x = (int) std::floor ((double) from / rampStep + 1.0) * rampStep; x < to; x += rampStep)
                edges.push_back (x);
        }
    }

    // A stretch the file plays straight, over the part of an area that it has audio for: nothing if it has none there.
    std::optional<Stretch> findStretch (const ClipWaveformInfo& clip, juce::Rectangle<int> area, const Span& span) const
    {
        // The time in the file at an x, as the clip plays it: stretched to the song's tempo, say, or going back from
        // its end while the clip plays backwards.
        const auto fileTime = [&] (int x) { return clip.fileTimeAt (span.beatAt (x)); };
        const auto backwards = clip.reversed;
        auto drawn = area;

        // Only where the file has audio, once the thumbnail knows how long it is.
        if (const auto length = thumbnail->getTotalLength(); length > 0.0)
        {
            const auto left = fileTime (drawn.getX()), right = fileTime (drawn.getRight());

            if (juce::exactlyEqual (left, right) || std::max (left, right) <= 0.0 || std::min (left, right) >= length)
                return {};

            const auto xAt = [&] (double time)
            { return drawn.getX() + (int) std::round ((time - left) / (right - left) * drawn.getWidth()); };

            if (const auto start = xAt (0.0), end = xAt (length); backwards)
                drawn = drawn.withLeft (std::max (drawn.getX(), end)).withRight (std::min (drawn.getRight(), start));
            else
                drawn = drawn.withLeft (std::max (drawn.getX(), start)).withRight (std::min (drawn.getRight(), end));
        }

        if (drawn.getWidth() <= 0)
            return {};

        // Backwards, the file is drawn from its later time to its earlier, mirrored into place.
        return Stretch { drawn, fileTime (backwards ? drawn.getRight() : drawn.getX()),
                         fileTime (backwards ? drawn.getX() : drawn.getRight()), juce::Decibels::decibelsToGain (clip.gain), backwards };
    }

    // Draws the stretches into a new mask, through JUCE's software renderer, at the display's scale.
    void drawMask (juce::Rectangle<int> area, float scale, const std::vector<Stretch>& stretches, const Span& span)
    {
        const auto padded = area.expanded (1);
        juce::Image drawn (juce::Image::SingleChannel, std::max (1, (int) std::ceil ((float) padded.getWidth() * scale)),
                           std::max (1, (int) std::ceil ((float) padded.getHeight() * scale)), true, juce::SoftwareImageType());
        {
            juce::Graphics g (drawn);
            g.addTransform (juce::AffineTransform::translation ((float) -padded.getX(), (float) -padded.getY()).scaled (scale));
            g.setColour (juce::Colour (maskColour));

            for (const auto& stretch : stretches)
            {
                const juce::Graphics::ScopedSaveState saved (g);

                if (stretch.backwards)
                    g.addTransform (juce::AffineTransform::scale (-1.0f, 1.0f, stretch.area.toFloat().getCentreX(), 0.0f));

                if (const auto closeIn = findCloseIn (stretch); closeIn.has_value() && canDraw (*closeIn))
                    drawSamples (g, stretch, closeIn->samplesPerPixel);
                else
                    thumbnail->drawChannels (g, stretch.area, stretch.from, stretch.to, stretch.gain);
            }
        }

        // As the display's own image, which the graphics card keeps from one paint to the next.
        ++levels->shared->drawings;
        mask = { juce::NativeImageType().convert (drawn), area, scale, stretches, levelsChanged, span };
    }

    // The clip's audio file, all of it (ClipWaveformInfo). Shown again once the file is known to be written again in its
    // place (its identity on the disk as last asked: model/engine/AudioFiles.h), which a paint never asks: a clip whose file
    // isn't there would ask at every paint.
    void showFile (const juce::File& file)
    {
        const auto identity = findKnownFileIdentity (file);

        if (thumbnail != nullptr && file == shownFile && (identity.isEmpty() || identity == shownIdentity))
        {
            // The thumbnail tells of its last levels just before it counts them (setLevels(), then the count, in
            // JUCE's readNextBlock()), so that message can come while one is still to count, and no other follows:
            // asked again here, as it paints, so that the reader never stays for that.
            if (hasEveryLevel())
                letGoOfReader();

            return;
        }

        shownFile = file;
        shownIdentity = identity;
        sampleRate = 0.0;
        samplesUnreadable = false;
        ++levelsChanged;
        forgetOpening();
        forgetSamples();
        readingHash.reset();

        if (thumbnail == nullptr)
        {
            thumbnail = std::make_unique<juce::AudioThumbnail> (samplesPerLevel, getAudioFormats(), levels->cache);
            thumbnail->addChangeListener (this); // repaints as it loads
        }
        else
        {
            thumbnail->clear(); // no other file's levels meanwhile, nor its reader
        }

        // Levels read before for the file as it is known: from the cache at once, in this paint, from memory (a copy of a
        // clip, the half of one split, a clip brought back by Undo).
        if (identity.isNotEmpty())
        {
            if (const auto found = levels->hashesByIdentity.find (Levels::getKey (file, identity)); found != levels->hashesByIdentity.end())
            {
                if (levels->cache.loadThumb (*thumbnail, found->second))
                {
                    sampleRate = levels->stored->getRate (found->second);
                    return;
                }

                levels->forget (found->second);
            }
        }

        open (file);
    }

    // Works out the file's hash in the background, and opens it there unless the cache has its levels, for the thumbnail
    // to take on the message thread (take()): JUCE's thumbnail, given the file as a source, asks the disk when it was
    // written, opens it and reads its header on the thread that gives it the source, which was a paint's.
    void open (const juce::File& file)
    {
        forgetOpening();
        opening = std::make_shared<Opening>();
        opening->waveform = this;

        levels->openings.add (
            [file, wanted = opening, stored = levels->stored, counts = levels->shared] (const BackgroundJobs::ShouldStop& shouldStop)
            {
                if (shouldStop() || ! wanted->wanted)
                    return;

                // The levels kept by the file and when it was written, as JUCE's source of a file keys them: by its path
                // alone, the cache gave the levels of the file it replaced. A file written again in its place has another
                // time, so new levels.
                const auto opened = std::make_shared<Opened>();

                if (file.existsAsFile())
                {
                    opened->hash = juce::FileInputSource (file, true).hashCode();
                    opened->cached = stored->contains (opened->hash);

                    if (! opened->cached && ! shouldStop())
                    {
                        if (const auto before = counts->getBeforeOpen())
                            before (file);

                        opened->reader = Levels::openReader (file, counts);
                    }
                }

                // A waveform that has gone, or wants another file, takes nothing: the file opened is let go here, on this
                // thread. If it goes after this, the message's end lets it go on the message thread, which closes it.
                if (! wanted->wanted)
                    return;

                juce::MessageManager::callAsync (
                    [wanted, opened]
                    {
                        if (wanted->waveform != nullptr)
                            wanted->waveform->take (*opened);
                    });
            });
    }

    // The file's levels from the cache; or, opened, read from it on the cache's thread (or found in the cache at once by
    // the thumbnail), the reader let go once they are in (changeListenerCallback()).
    void take (Opened& opened)
    {
        forgetOpening();

        if (opened.cached)
        {
            // Gone from the cache since (it keeps the most recently used): opened after all.
            if (! levels->cache.loadThumb (*thumbnail, opened.hash))
            {
                levels->forget (opened.hash);
                open (shownFile);
                return;
            }

            sampleRate = levels->stored->getRate (opened.hash);
            levels->remember (opened.hash, sampleRate, shownFile, shownIdentity);
        }
        else
        {
            if (opened.reader != nullptr)
            {
                readingHash = opened.hash;
                readingLength = opened.reader->lengthInSamples;
                sampleRate = opened.reader->sampleRate;
            }

            thumbnail->setReader (opened.reader.release(), opened.hash);
        }

        ++levelsChanged;
        mask = {};

        if (loaded != nullptr)
            loaded();
    }

    // What it waited for opened is no longer wanted.
    void forgetOpening()
    {
        if (opening != nullptr)
        {
            opening->wanted = false;
            opening->waveform = nullptr;
            opening = nullptr;
        }
    }

    JUCE_DECLARE_NON_COPYABLE (Waveform)
};

//==============================================================================
ClipWaveforms::ClipWaveforms()
    : shared (std::make_shared<Shared>())
{
}

ClipWaveforms::~ClipWaveforms() = default;

std::unique_ptr<ClipWaveform> ClipWaveforms::makeWaveform (ProjectContext& context, ClipID clip, std::function<void()> loaded)
{
    auto kept = levels.lock();

    if (kept == nullptr)
    {
        kept = std::make_shared<Levels> (shared);
        levels = kept;
    }

    return std::make_unique<Waveform> (std::move (kept), context, clip, std::move (loaded));
}

void ClipWaveforms::setBeforeFileOpens (std::function<void (const juce::File&)> before)
{
    const std::scoped_lock held (shared->beforeOpenLock);
    shared->beforeOpen = std::move (before);
}

void ClipWaveforms::setBeforeSamplesRead (std::function<void (const juce::File&)> before)
{
    const std::scoped_lock held (shared->beforeOpenLock);
    shared->beforeSamples = std::move (before);
}

ClipWaveforms::Files ClipWaveforms::countFiles() const
{
    return { shared->opens.load(),       shared->opensOnMessageThread.load(), shared->readersAlive.load(),
             shared->sampleReads.load(), shared->sampleReadersAlive.load(),   shared->drawings.load() };
}
} // namespace phazite::ui
