// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundView.h"
#include "model/base/Json.h"
#include "model/base/Numbers.h"
#include "model/engine/AudioFiles.h"
#include "ui/components/ValueText.h"
#include "ui/theme/LookAndFeel.h"

#include <cmath>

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
        const auto layout = channels == 1   ? juce::String (said::layouts::mono)
                            : channels == 2 ? juce::String (said::layouts::stereo)
                                            : juce::String (said::layouts::many (channels));
        return bits > 0 ? juce::String (said::format::withBits (formatSampleRate (sampleRate), bits, layout))
                        : juce::String (said::format::plain (formatSampleRate (sampleRate), layout));
    }

    // A loop's tempo from its tags ("120 BPM"), as the library found it in its name.
    std::optional<double> getTaggedTempo (const LibraryItem& item)
    {
        for (const auto& tag : item.tags)
            if (tag.endsWith (" BPM"))
                return readDouble (tag.upToFirstOccurrenceOf (" ", false, false));

        return {};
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
} // namespace

SoundView::SoundView()
{
    setTitle (words::soundView::titles::sound);
    setDescription (words::soundView::descriptions::theSelectedSoundsWaveform);
    formats.registerBasicFormats();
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

    if (const auto reader = file.existsAsFile() ? makeAudioReader (formats, file) : nullptr; reader != nullptr && reader->sampleRate > 0.0)
    {
        const auto seconds = (double) reader->lengthInSamples / reader->sampleRate;
        juce::StringArray parts;

        if (item->tags.contains ("Loop"))
        {
            parts.add (words::soundView::texts::loop);

            if (const auto tempo = getTaggedTempo (*item); tempo.has_value() && *tempo > 0.0)
            {
                parts.add (units::tempo (juce::roundToInt (*tempo)));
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
