// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundView.h"
#include "model/base/Numbers.h"
#include "model/engine/AudioFiles.h"
#include "services/BrowserModel.h"
#include "ui/components/ValueText.h"
#include "ui/theme/LookAndFeel.h"

#include <cmath>
#include <memory>

#include <PhaziteText/ui-audioclip.h>
#include <PhaziteText/ui-browser.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::browser;
namespace units = ::phazite::text::units;

namespace
{
    constexpr int detailsHeight = 18;

    const juce::String separator { words::soundView::separator };

    // A second or less to the hundredth, as a one-shot's length matters to it; minutes and seconds past a minute.
    juce::String describeSeconds (double seconds)
    {
        return seconds < 60.0 ? juce::String (units::seconds (juce::String (seconds, seconds < 10.0 ? 2 : 1))) : formatDuration (seconds);
    }

    juce::String describeFormat (double sampleRate, int bits, int channels)
    {
        namespace said = words::soundView;
        namespace layouts = ::phazite::text::ui::audioclip::audioClipEditor::channels; // the audio clip editor's
        const auto layout = channels == 1   ? juce::String (layouts::mono)
                            : channels == 2 ? juce::String (layouts::stereo)
                                            : juce::String (layouts::many (channels));
        return bits > 0 ? juce::String (said::format::withBits (formatSampleRate (sampleRate), bits, layout))
                        : juce::String (said::format::plain (formatSampleRate (sampleRate), layout));
    }

    // How long a loop lasts at its tempo: whole bars of four beats, or else beats.
    juce::String describeBeats (double beats)
    {
        const auto bars = beats / 4.0;

        if (std::abs (bars - std::round (bars)) < 0.05 && bars >= 0.95)
        {
            const auto whole = roundToWhole<int> (bars); // a file's length, as its header says it
            return units::beats::bars (whole);
        }

        return units::beats::decimal (juce::String (beats, 1));
    }

    // The format the waveform's file is read in: whichever it is, by a reader made as every other one is (makeAudioReader()),
    // which reads an MP3 in place and refuses what isn't sound. JUCE's thumbnail, which makes its reader itself, of a stream,
    // and lets it go a while after its last use, so that the file isn't kept open, takes only a format.
    class SoundFormat final : public juce::AudioFormat
    {
    public:
        SoundFormat()
            : juce::AudioFormat ("Sound", "") // not user text: a name for JUCE's list of formats
        {
        }

        juce::Array<int> getPossibleSampleRates() override { return {}; }
        juce::Array<int> getPossibleBitDepths() override { return {}; }
        bool canDoStereo() override { return true; }
        bool canDoMono() override { return true; }

        juce::AudioFormatReader* createReaderFor (juce::InputStream* stream, bool deleteStreamIfOpeningFails) override
        {
            const auto* ofFile = dynamic_cast<const juce::FileInputStream*> (stream);
            auto reader = ofFile != nullptr ? makeAudioReader (ofFile->getFile()) : nullptr;

            if (reader != nullptr || deleteStreamIfOpeningFails)
                delete stream; // which a reader takes over: this one has its own of the same file

            return reader.release();
        }

        std::unique_ptr<juce::AudioFormatWriter> createWriterFor (std::unique_ptr<juce::OutputStream>&,
                                                                  const juce::AudioFormatWriterOptions&) override
        {
            return {};
        }
    };
} // namespace

SoundView::SoundView()
{
    setTitle (words::soundView::titles::sound);
    setDescription (words::soundView::descriptions::theSelectedSoundsWaveform);
    formats.registerFormat (new SoundFormat(), true);
    thumbnail.addChangeListener (this);
}

SoundView::~SoundView()
{
    thumbnail.removeChangeListener (this);

    // The cache's thread stopped first, however long the slice of a file it reads takes: JUCE's own stop, as the cache goes,
    // ends a thread that hasn't stopped within 2 s by force, which can leave a lock it held held for ever.
    // JUCE workaround W1 (docs/juce-workarounds.md).
    cache.getTimeSliceThread().stopThread (-1);
}

void SoundView::show (const std::optional<LibraryItem>& item)
{
    const auto file = item.has_value() && item->kind == LibraryItem::Kind::sound ? item->file : juce::File();

    if (file == shown)
        return;

    shown = file;
    details = {};
    thumbnail.setSource (file.existsAsFile() ? new juce::FileInputSource (file) : nullptr);

    if (const auto reader = file.existsAsFile() ? makeAudioReader (file) : nullptr; reader != nullptr && reader->sampleRate > 0.0)
    {
        const auto seconds = (double) reader->lengthInSamples / reader->sampleRate;
        juce::StringArray parts;

        // A loop, and its tempo, as the library found them (its tags, which the browser's model reads).
        if (isLoop (*item))
        {
            parts.add (words::soundView::texts::loop);

            if (const auto tempo = getTempo (*item); tempo.has_value() && *tempo > 0)
            {
                parts.add (units::tempo (*tempo));
                parts.add (describeBeats (seconds * *tempo / 60.0));
            }
        }
        else
        {
            parts.add (words::soundView::texts::oneShot);
        }

        parts.add (describeSeconds (seconds));
        parts.add (describeFormat (reader->sampleRate, (int) reader->bitsPerSample, (int) reader->numChannels));
        details = parts.joinIntoString (separator);
    }

    setDescription (details.isNotEmpty() ? details : juce::String (words::soundView::texts::noSoundSelected));
    repaint();
}

void SoundView::paint (juce::Graphics& g)
{
    if (! showsSound())
        return;

    const auto& p = getPalette (*this);
    auto area = getLocalBounds();
    const auto text = area.removeFromBottom (detailsHeight);
    area.removeFromBottom (Space::xs);

    g.setColour (p.surfaceRaised);
    g.fillRoundedRectangle (area.toFloat(), cornerRadius);

    if (thumbnail.getTotalLength() > 0.0)
    {
        g.setColour (p.accent);
        thumbnail.drawChannels (g, area.reduced (Space::xs), 0.0, thumbnail.getTotalLength(), 1.0f);
    }

    g.setColour (p.textMuted);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (details, text, juce::Justification::centredLeft, true);
}
} // namespace phazite::ui
