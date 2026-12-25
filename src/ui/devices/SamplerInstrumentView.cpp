// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SamplerInstrumentView.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "model/base/Numbers.h"
#include "model/base/RealPath.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/Sfz.h"
#include "player/devices/InstrumentLoads.h"
#include "text/Text.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/player-devices.h>
#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using Region = InstrumentInfo::Region;
    using devices::SamplerInstrument;

    //==========================================================================
    // The words it shows, together.
    namespace said = words::samplerInstrumentView;
    namespace sizes = ::phazite::text::units::bytes;
    constexpr text::Text noneText = said::none;
    constexpr text::Text chooseText = words::samplerEditor::texts::chooseAnSfzFile;
    constexpr text::Text chooseTip = said::chooseTip;
    constexpr text::Text reloadText = said::reload;
    constexpr text::Text reloadTip = said::reloadTip;
    constexpr text::Text leftOutTip = said::leftOutTip;
    constexpr text::Text copyText = said::copy;
    constexpr text::Text copyTip = said::copyTip;
    constexpr text::Text closeText = ::phazite::text::ui::components::buttons::close;
    constexpr text::Text closeTip = said::closeTip;
    constexpr text::Text cardTitle = said::cardTitle;
    constexpr text::Text cardTip = said::cardTip;
    constexpr text::Text mapTitle = said::mapTitle;
    constexpr text::Text loadBarTitle = said::loadBarTitle;
    constexpr text::Text sizeTitle = said::sizeTitle;
    constexpr text::Text messageTitle = said::messageTitle;
    constexpr text::Text dropHint = said::dropHint;
    constexpr text::Text soundDropHint = said::soundDropHint;

    // A name from the instrument's files as the window may show it: without controls, bidirectional or invisible characters,
    // and not too long (sfz::makeShowable()). What the model hands over is so already (the instrument's name, the files of a
    // problem and those not found); this is for what the view reads itself: the file's own name, and the settings' names.
    juce::String showable (const juce::String& text)
    {
        const auto shown = sfz::makeShowable (text.toStdString());
        return juce::String::fromUTF8 (shown.data(), (int) shown.size());
    }

    juce::String showable (const std::string& text)
    {
        const auto shown = sfz::makeShowable (text);
        return juce::String::fromUTF8 (shown.data(), (int) shown.size());
    }

    juce::String describeBytes (std::int64_t bytes)
    {
        const auto megabytes = (double) bytes / (1024.0 * 1024.0);

        if (megabytes >= 1024.0)
            return sizes::gigabytes (juce::String (megabytes / 1024.0, 1));

        if (megabytes >= 10.0)
            return sizes::megabytes (juce::roundToInt (megabytes));

        if (megabytes >= 0.1)
            return sizes::megabytes (juce::String (megabytes, 1));

        return sizes::kilobytes (juce::roundToInt ((double) bytes / 1024.0));
    }

    juce::String describeWhy (const InstrumentInfo& info)
    {
        const auto include = info.problemInclude;

        namespace why = said::why;

        switch (info.problem)
        {
            case sfz::Problem::tooLarge:
                return why::tooLarge;
            case sfz::Problem::notText:
                return why::notText;
            case sfz::Problem::includeRefused:
                return include.isNotEmpty() ? juce::String (why::includeRefused (include))
                                            : juce::String (::phazite::text::player::devices::instruments::problems::includeRefused);
            case sfz::Problem::fileMissing:
                return include.isNotEmpty() ? juce::String (why::includeMissing (include))
                                            : juce::String (::phazite::text::player::devices::instruments::problems::fileMissing);
            case sfz::Problem::includeLoop:
                return include.isNotEmpty() ? juce::String (why::includeLoopThrough (include)) : juce::String (why::includeLoop);
            case sfz::Problem::includesTooDeep:
                return why::includesTooDeep (sfz::Limits {}.mostIncludeDepth);
            case sfz::Problem::damaged:
                return why::damaged;
            case sfz::Problem::stopped:
                return why::stopped;
            case sfz::Problem::none:
                break;
        }

        return why::unread;
    }

    // A group of the card: its heading with its count, a sentence, and its lines.
    void addGroup (juce::String& text, const juce::String& heading, std::int64_t count, const juce::String& sentence,
                   const juce::StringArray& lines)
    {
        if (count <= 0)
            return;

        if (text.isNotEmpty())
            text << "\n\n";

        text << juce::String (said::card::withCount (heading, withThousands (count))) << "\n" << sentence;

        for (const auto& line : lines)
            text << "\n    " << line;
    }

    juce::StringArray listNames (const std::vector<sfz::Counted>& names, int others)
    {
        juce::StringArray lines;

        for (const auto& name : names)
            lines.add (name.count > 1 ? juce::String (said::card::times (showable (name.name), withThousands (name.count)))
                                      : showable (name.name));

        if (others > 0)
            lines.add (said::card::andMore (withThousands (others)));

        return lines;
    }

    // Why regions were left out, each reason a sentence with its count, as a musician reads it.
    juce::StringArray listReasons (const InstrumentInfo& info)
    {
        juce::StringArray lines;
        // Each reason a plural, its count written with thousands' commas.
        const auto add = [&lines] (int count, text::Built (*reason) (text::Count, text::Part))
        {
            if (count > 0)
                lines.add (reason (count, withThousands (count)));
        };

        namespace reasons = said::reasons;
        const auto& reader = info.leftOut;
        add (reader.noSample, reasons::noSample);
        add (reader.generated, reasons::generated);
        add (reader.pathRefused, reasons::pathRefused);
        add (reader.trigger, reasons::trigger);
        add (reader.emptyRange, reasons::emptyRange);
        add (reader.keyswitch, reasons::keyswitch);
        add (reader.controller, reasons::controller);
        add (reader.beyondLimits, reasons::beyondLimits);

        const auto& loading = info.leftOutLoading;
        add (loading.notFound, reasons::notFound);
        add (loading.notSound, reasons::notSound);
        add (loading.tooLarge, reasons::tooLarge);
        add (loading.outsideFolder, reasons::outsideFolder);
        add (loading.namesAlike, reasons::namesAlike);
        add (loading.startPastEnd, reasons::startPastEnd);
        return lines;
    }

    bool sameRegions (const std::vector<Region>& a, const std::vector<Region>& b)
    {
        return std::equal (a.begin(), a.end(), b.begin(), b.end(),
                           [] (const Region& x, const Region& y)
                           {
                               return x.lowKey == y.lowKey && x.highKey == y.highKey && x.lowVelocity == y.lowVelocity
                                      && x.highVelocity == y.highVelocity && x.trigger == y.trigger && x.pedal == y.pedal;
                           });
    }

    // Whether a region plays as a key goes down, at any pedal: else it is drawn in the band along the map's top.
    bool isInBand (const Region& region)
    {
        return region.trigger != SamplerInstrument::Trigger::keyDown || region.pedal != SamplerInstrument::Pedal::any;
    }
} // namespace

//==============================================================================
juce::String describeInstrumentProblem (const InstrumentInfo& info)
{
    if (info.state != InstrumentInfo::State::failed)
        return {};

    const auto why = describeWhy (info);
    const auto where = info.problemFile.isNotEmpty() ? info.problemFile : showable (info.file.getFileName());

    if (info.problemLine > 0)
        return said::problem::atLine (info.name, why, where, withThousands (info.problemLine));

    if (info.problemFile.isNotEmpty())
        return said::problem::inFile (info.name, why, where);

    return said::problem::plain (info.name, why);
}

juce::String describeInstrumentLeftOut (const InstrumentInfo& info)
{
    juce::StringArray parts;
    const auto unread = (int) info.unread.size() + info.unreadOthers;
    const auto regions = info.leftOut.total() + info.leftOutLoading.total();

    if (unread > 0)
        parts.add (said::leftOut::settings (unread, withThousands (unread)));

    if (regions > 0)
        parts.add (said::leftOut::regions (regions, withThousands (regions)));

    if (info.notFoundCount > 0)
        parts.add (said::leftOut::files (info.notFoundCount, withThousands (info.notFoundCount)));

    // What playing it from the disk met, once it met any.
    if (const auto cut = (std::int64_t) info.notesCutShort; cut > 0)
        parts.add (said::fromDisk::notesCutShort (cut, withThousands (cut)));

    if (info.recordingsUnreadable > 0)
        parts.add (said::fromDisk::unreadable (info.recordingsUnreadable, withThousands (info.recordingsUnreadable)));

    return text::joinList (parts);
}

juce::String describeInstrumentLeftOutCard (const InstrumentInfo& info)
{
    juce::String text;
    const auto unread = (int) info.unread.size() + info.unreadOthers;
    const auto atStart = (int) info.readAtStart.size() + info.readAtStartOthers;
    const auto regions = info.leftOut.total() + info.leftOutLoading.total();

    addGroup (text, words::samplerInstrumentView::texts::settingsNotRead, unread,
              words::samplerInstrumentView::texts::theInstrumentGivesThese, listNames (info.unread, info.unreadOthers));
    addGroup (text, words::samplerInstrumentView::texts::settingsReadAsThey, atStart,
              words::samplerInstrumentView::texts::theseFollowAController, listNames (info.readAtStart, info.readAtStartOthers));
    addGroup (text, words::samplerInstrumentView::texts::regionsLeftOut, regions, words::samplerInstrumentView::texts::theseRegionsDontPlay,
              listReasons (info));

    juce::StringArray files (info.notFound.data(), (int) info.notFound.size());

    if (info.notFoundCount > (int) info.notFound.size())
        files.add (said::card::andMore (withThousands (info.notFoundCount - (int) info.notFound.size())));

    addGroup (text, words::samplerInstrumentView::texts::filesNotFound, info.notFoundCount,
              words::samplerInstrumentView::texts::theseRecordingsArentWhere, files);
    addGroup (text, said::fromDisk::notesCutShortHeading, (std::int64_t) info.notesCutShort, said::fromDisk::notesCutShortWhy, {});
    addGroup (text, said::fromDisk::unreadableHeading, info.recordingsUnreadable, said::fromDisk::unreadableWhy, {});
    return text;
}

juce::String describeInstrumentSize (const InstrumentInfo& info)
{
    const auto regions = (int) info.regions.size();

    // What it keeps in memory, and what it reads from the disk as it plays, once it reads any so.
    if (info.recordingsOnDisk > 0)
        return said::fromDisk::sizeWithDisk (said::counts::regions (regions, withThousands (regions)),
                                             said::counts::recordings (info.recordings, withThousands (info.recordings)),
                                             describeBytes (info.bytes), describeBytes (info.bytesOnDisk));

    // One of Phazite's own holds notes made as it loads, and no recording.
    if (info.recordings == 0)
        return said::sizeMade (said::counts::regions (regions, withThousands (regions)), describeBytes (info.bytes));

    return said::size (said::counts::regions (regions, withThousands (regions)),
                       said::counts::recordings (info.recordings, withThousands (info.recordings)), describeBytes (info.bytes));
}

juce::String describeInstrumentMap (const InstrumentInfo& info)
{
    // The keys any region plays as a key goes down; the most velocity layers any key has (its distinct ranges of velocity);
    // and what plays as a key comes up.
    std::set<int> keys;
    std::array<std::set<std::pair<int, int>>, 128> layers;
    auto releases = 0;

    for (const auto& region : info.regions)
    {
        if (region.trigger == SamplerInstrument::Trigger::keyUp)
        {
            ++releases;
            continue;
        }

        for (auto key = std::max (0, region.lowKey); key <= std::min (127, region.highKey); ++key)
        {
            keys.insert (key);
            layers[(size_t) key].insert ({ region.lowVelocity, region.highVelocity });
        }
    }

    size_t most = 0;

    for (const auto& each : layers)
        most = std::max (most, each.size());

    namespace counts = said::counts;
    const auto regions = (int) info.regions.size();
    const auto keyCount = (int) keys.size();
    const auto layerCount = (int) most;
    const juce::String layout (said::map::layout (counts::regions (regions, withThousands (regions)),
                                                  counts::keys (keyCount, withThousands (keyCount)),
                                                  counts::velocityLayers (layerCount, withThousands (layerCount))));

    if (releases > 0)
        return said::map::withReleases (layout, counts::releaseSounds (releases, withThousands (releases)));

    return layout;
}

//==============================================================================
// The regions over a keyboard, drawn once into a picture.
class SamplerInstrumentView::Map : public juce::Component
{
public:
    Map()
    {
        setTitle (mapTitle);
        setInterceptsMouseClicks (false, false);
    }

    void setRegions (const std::vector<Region>& regions, const juce::String& summary)
    {
        setDescription (summary);
        setHelpText (summary);

        if (sameRegions (regions, shown))
            return;

        shown = regions;
        band = std::any_of (shown.begin(), shown.end(), isInBand);
        picture = {};
        repaint();
    }

    int countMade() const noexcept { return made; }

    // The keys it shows: from the C at or below the lowest any region plays, to the B at or above the highest.
    std::pair<int, int> getKeys() const
    {
        if (shown.empty())
            return { 36, 95 };

        auto low = 127, high = 0;

        for (const auto& region : shown)
        {
            low = std::min (low, std::clamp (region.lowKey, 0, 127));
            high = std::max (high, std::clamp (region.highKey, 0, 127));
        }

        return { low - low % 12, std::min (127, high + 11 - high % 12) };
    }

    juce::Rectangle<float> getRegionArea (size_t index) const
    {
        if (index >= shown.size())
            return {};

        const auto& region = shown[index];
        const auto [first, last] = getKeys();
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        const auto column = area.getWidth() / (float) (last - first + 1);
        const auto x = [&] (int key) { return area.getX() + (float) (std::clamp (key, first, last + 1) - first) * column; };
        const auto left = x (region.lowKey), right = x (region.highKey + 1);

        if (isInBand (region))
            return juce::Rectangle<float>::leftTopRightBottom (left, getBand().getY(), right, getBand().getBottom());

        const auto velocities = getVelocities();
        const auto y = [&velocities] (int velocity)
        { return velocities.getBottom() - (float) (std::clamp (velocity, 1, 128) - 1) / 127.0f * velocities.getHeight(); };
        return juce::Rectangle<float>::leftTopRightBottom (left, y (region.highVelocity + 1), right, y (region.lowVelocity));
    }

    void paint (juce::Graphics& g) override
    {
        const auto scale = g.getInternalContext().getPhysicalPixelScaleFactor();

        if (picture.isNull() || ! juce::approximatelyEqual (pictureScale, scale))
            makePicture (scale);

        g.drawImageTransformed (picture, juce::AffineTransform::scale (1.0f / pictureScale));
    }

    void resized() override { picture = {}; }
    void lookAndFeelChanged() override { picture = {}; }

private:
    std::vector<Region> shown;
    juce::Image picture;
    float pictureScale = 1.0f;
    int made = 0;
    bool band = false; // some region is drawn in the band along the top

    bool hasBand() const noexcept { return band; }

    juce::Rectangle<float> getKeyboard() const { return getLocalBounds().toFloat().reduced (1.0f).removeFromBottom ((float) Space::m); }

    juce::Rectangle<float> getBand() const
    {
        return hasBand() ? getLocalBounds().toFloat().reduced (1.0f).removeFromTop ((float) Space::s) : juce::Rectangle<float>();
    }

    juce::Rectangle<float> getVelocities() const
    {
        auto area = getLocalBounds().toFloat().reduced (1.0f);
        area.removeFromBottom ((float) Space::m + 1.0f);

        if (hasBand())
            area.removeFromTop ((float) Space::s + 1.0f);

        return area;
    }

    void makePicture (float scale)
    {
        pictureScale = scale;
        const auto width = std::max (1, juce::roundToInt ((float) getWidth() * scale));
        const auto height = std::max (1, juce::roundToInt ((float) getHeight() * scale));
        picture = juce::Image (juce::Image::ARGB, width, height, true, juce::SoftwareImageType());
        ++made;

        juce::Graphics g (picture);
        g.addTransform (juce::AffineTransform::scale (scale));
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());

        // Each region a see-through block, outlined: where they overlap, the blocks darken one another.
        for (size_t i = 0; i < shown.size(); ++i)
        {
            const auto block = getRegionArea (i);
            const auto colour = isInBand (shown[i]) ? p.accent : tint;
            g.setColour (colour.withAlpha (GraphTint::spectrumFill));
            g.fillRect (block);
            g.setColour (colour.withAlpha (GraphTint::spectrumLine));
            g.drawRect (block, 1.0f);
        }

        // The keyboard, the Cs named above it.
        const auto [first, last] = getKeys();
        const auto keyboard = getKeyboard();
        const auto column = keyboard.getWidth() / (float) (last - first + 1);
        g.setFont (juce::FontOptions (TextSize::small));

        for (auto key = first; key <= last; ++key)
        {
            const auto keyArea =
                juce::Rectangle<float> (keyboard.getX() + (float) (key - first) * column, keyboard.getY(), column, keyboard.getHeight());
            g.setColour (juce::MidiMessage::isMidiNoteBlack (key) ? getBlackKeyColour (p) : getWhiteKeyColour (p));
            g.fillRect (keyArea);
            g.setColour (p.border);
            g.drawVerticalLine (juce::roundToInt (keyArea.getX()), keyArea.getY(), keyArea.getBottom());

            if (key % 12 == 0)
            {
                g.setColour (p.textMuted);
                g.drawText (juce::MidiMessage::getMidiNoteName (key, true, true, 4),
                            juce::Rectangle<float> (keyArea.getX() + 2.0f, keyboard.getY() - TextSize::small - 2.0f, column * 12.0f,
                                                    TextSize::small),
                            juce::Justification::centredLeft, false);
            }
        }
    }
};

//==============================================================================
// How far a load is: a bar of its files read of how many in all, with the count, which a screen reader reads.
class SamplerInstrumentView::LoadBar : public juce::Component
{
public:
    LoadBar()
    {
        setTitle (loadBarTitle);
        setInterceptsMouseClicks (false, false);
    }

    void show (int filesDone, int filesInAll)
    {
        if (done == filesDone && all == filesInAll)
            return;

        done = filesDone;
        all = filesInAll;
        repaint();

        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
    }

    juce::String getText() const { return said::filesRead (all, withThousands (done), withThousands (all)); }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        auto area = getLocalBounds().toFloat();
        const auto track = area.removeFromTop ((float) Space::s);
        g.setColour (p.surfaceRaised);
        g.fillRoundedRectangle (track, getShapeCorner (*this, cornerRadius));
        g.setColour (p.accent);
        g.fillRoundedRectangle (track.withWidth (track.getWidth() * (float) done / (float) std::max (1, all)),
                                getShapeCorner (*this, cornerRadius));
        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        g.drawText (getText(), area, juce::Justification::centred, false);
    }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        class Value final : public juce::AccessibilityTextValueInterface
        {
        public:
            explicit Value (const LoadBar& b)
                : bar (b)
            {
            }

            bool isReadOnly() const override { return true; }
            juce::String getCurrentValueAsString() const override { return bar.getText(); }
            void setValueAsString (const juce::String&) override {}

        private:
            const LoadBar& bar;
        };

        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::progressBar, juce::AccessibilityActions(),
                                                             juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
    }

private:
    int done = -1, all = -1;
};

//==============================================================================
SamplerInstrumentView::SamplerInstrumentView (const DeviceHandle& handle, std::function<void()> chooseFile,
                                              std::function<bool (const juce::File&)> dropFile)
    : device (handle),
      choose (std::move (chooseFile)),
      drop (std::move (dropFile)),
      loadBar (std::make_unique<LoadBar>()),
      map (std::make_unique<Map>())
{
    setTitle (messageTitle);

    const auto button = [this] (juce::TextButton& b, const juce::String& text, const juce::String& tip)
    {
        b.setButtonText (text);
        b.setTitle (text);
        b.setTooltip (tip);
        addChildComponent (b);
    };

    button (chooseButton, chooseText, chooseTip);
    button (reloadButton, reloadText, reloadTip);
    button (leftOutButton, {}, leftOutTip);
    button (copyButton, copyText, copyTip);
    button (closeButton, closeText, closeTip);
    setButtonIntent (chooseButton, ButtonIntent::open);
    chooseButton.onClick = [this]
    {
        if (choose != nullptr)
            choose();
    };
    setButtonIntent (reloadButton, ButtonIntent::act);
    reloadButton.onClick = [this] { reloadInstrument (device); };
    setButtonIntent (leftOutButton, ButtonIntent::open);
    leftOutButton.onClick = [this] { openCard(); };
    setButtonIntent (copyButton, ButtonIntent::act);
    copyButton.onClick = [this] { juce::SystemClipboard::copyTextToClipboard (card.getText()); };
    setButtonIntent (closeButton, ButtonIntent::act);
    closeButton.onClick = [this] { closeCard(); };

    sizeLabel.setTitle (sizeTitle);
    sizeLabel.setFont (juce::FontOptions (TextSize::small));
    sizeLabel.setJustificationType (juce::Justification::centredLeft);
    setThemeColour (sizeLabel, juce::Label::textColourId, &Palette::textMuted);
    addChildComponent (sizeLabel);

    card.setTitle (cardTitle);
    card.setTooltip (cardTip);
    card.setMultiLine (true, true);
    card.setReadOnly (true);
    card.setCaretVisible (false);
    card.setScrollbarsShown (true);
    card.setFont (juce::FontOptions (TextSize::small));
    card.onEscapeKey = [this] { closeCard(); };
    addChildComponent (card);

    addChildComponent (*loadBar);
    addChildComponent (*map);
    refresh (true);
}

SamplerInstrumentView::~SamplerInstrumentView() = default;

void SamplerInstrumentView::refresh (bool always)
{
    // Asked again once any load moved on, or the sampler names another file (an Undo, a file put on it, perhaps one loaded
    // already, which moves no load): not at each tick, where the path compared is the song's own text, read without making
    // anything (DeviceHandle::getInstrumentPath()).
    const auto loads = getInstrumentLoadsVersion();
    const auto path = device.getInstrumentPath();

    if (! always && everAsked && loads == shownLoads && path == shownPath)
    {
        // What moves as it plays, with no load moving on (the notes cut short, the recordings that failed): asked alone at
        // each tick, and shown only once a count shown changed: compared as they are, which allocates nothing and stays exact
        // past what a float holds.
        if (shown.state == InstrumentInfo::State::loaded)
            if (const auto counts = getInstrumentPlayCounts (device); counts != shownCounts)
            {
                shownCounts = counts;
                shown.notesCutShort = counts.notesCutShort;
                shown.recordingsUnreadable = counts.recordingsUnreadable;
                show();
            }

        return;
    }

    const auto first = ! std::exchange (everAsked, true); // shown whatever it is: none is shown too
    shownLoads = loads;
    shownPath = path;
    ++asked;
    auto info = getInstrumentInfo (device);
    const auto changed =
        info.state != shown.state || info.filesDone != shown.filesDone || info.filesInAll != shown.filesInAll || info.file != shown.file
        || info.problem != shown.problem || info.problemLine != shown.problemLine || info.problemFile != shown.problemFile
        || info.problemInclude != shown.problemInclude || info.recordings != shown.recordings || info.bytes != shown.bytes
        || info.recordingsOnDisk != shown.recordingsOnDisk || info.bytesOnDisk != shown.bytesOnDisk
        || ! sameRegions (info.regions, shown.regions) || describeInstrumentLeftOutCard (info) != describeInstrumentLeftOutCard (shown);
    shown = std::move (info);
    shownCounts = { .notesCutShort = shown.notesCutShort, .recordingsUnreadable = shown.recordingsUnreadable }; // the ticks' from these

    if (changed || first)
        show();
}

void SamplerInstrumentView::show()
{
    using State = InstrumentInfo::State;
    const auto state = shown.state;
    const auto leftOut = describeInstrumentLeftOut (shown);

    if (state != State::loaded || leftOut.isEmpty())
        cardOpen = false;

    message = state == State::none      ? juce::String (noneText)
              : state == State::loading ? juce::String (said::loading (shown.name))
              : state == State::failed  ? describeInstrumentProblem (shown)
                                        : juce::String();
    setDescription (message);
    setHelpText (message);

    loadBar->show (shown.filesDone, shown.filesInAll);
    map->setRegions (shown.regions, describeInstrumentMap (shown));
    sizeLabel.setText (describeInstrumentSize (shown), juce::dontSendNotification);
    sizeLabel.setTooltip (describeInstrumentSize (shown));
    leftOutButton.setButtonText (leftOut);
    leftOutButton.setTitle (leftOut);

    if (const auto cardText = describeInstrumentLeftOutCard (shown); card.getText() != cardText)
        card.setText (cardText, false);

    const auto loaded = state == State::loaded;
    chooseButton.setVisible (state == State::none || state == State::failed);
    reloadButton.setVisible (state == State::failed);
    loadBar->setVisible (state == State::loading);
    map->setVisible (loaded && ! cardOpen);
    sizeLabel.setVisible (loaded && ! cardOpen);
    leftOutButton.setVisible (loaded && ! cardOpen && leftOut.isNotEmpty());
    card.setVisible (cardOpen);
    copyButton.setVisible (cardOpen);
    closeButton.setVisible (cardOpen);
    resized();
    repaint();
}

const InstrumentInfo& SamplerInstrumentView::getShown() const noexcept
{
    return shown;
}

juce::String SamplerInstrumentView::getMessage() const
{
    return message;
}

juce::Component& SamplerInstrumentView::getLoadBar() const
{
    return *loadBar;
}

juce::Button& SamplerInstrumentView::getChooseButton() const
{
    return const_cast<juce::TextButton&> (chooseButton);
}

juce::Button& SamplerInstrumentView::getReloadButton() const
{
    return const_cast<juce::TextButton&> (reloadButton);
}

juce::Component& SamplerInstrumentView::getMap() const
{
    return *map;
}

juce::Rectangle<float> SamplerInstrumentView::getRegionArea (size_t region) const
{
    return map->getRegionArea (region);
}

juce::String SamplerInstrumentView::getSizeText() const
{
    return sizeLabel.getText();
}

juce::Button& SamplerInstrumentView::getLeftOutButton() const
{
    return const_cast<juce::TextButton&> (leftOutButton);
}

juce::TextEditor& SamplerInstrumentView::getCard() const
{
    return const_cast<juce::TextEditor&> (card);
}

juce::Button& SamplerInstrumentView::getCopyButton() const
{
    return const_cast<juce::TextButton&> (copyButton);
}

juce::Button& SamplerInstrumentView::getCloseButton() const
{
    return const_cast<juce::TextButton&> (closeButton);
}

void SamplerInstrumentView::openCard()
{
    if (shown.state != InstrumentInfo::State::loaded || describeInstrumentLeftOut (shown).isEmpty())
        return;

    cardOpen = true;
    show();

    if (card.isShowing()) // not while the part is on a page of the editor that doesn't show
        card.grabKeyboardFocus();
}

void SamplerInstrumentView::closeCard()
{
    if (! cardOpen)
        return;

    cardOpen = false;
    show();

    if (leftOutButton.isShowing())
        leftOutButton.grabKeyboardFocus();
}

int SamplerInstrumentView::countMapsMade() const noexcept
{
    return map->countMade();
}

void SamplerInstrumentView::resized()
{
    auto area = getLocalBounds();
    const auto bestWidth = [] (juce::TextButton& b) { return b.getBestWidthForHeight (controlHeight) + Space::m; };

    if (cardOpen)
    {
        auto bottom = area.removeFromBottom (controlHeight);
        closeButton.setBounds (bottom.removeFromRight (bestWidth (closeButton)));
        bottom.removeFromRight (Space::xs);
        copyButton.setBounds (bottom.removeFromRight (bestWidth (copyButton)));
        area.removeFromBottom (Space::xs);
        card.setBounds (area);
        return;
    }

    // Loaded: the map, and under it the line of its size and that of what it left out.
    {
        auto bottom = area.removeFromBottom (controlHeight);
        auto lines = area;
        lines.removeFromBottom (Space::xs);
        map->setBounds (lines);
        const auto leftOutWidth = std::min (bottom.getWidth() / 2, bestWidth (leftOutButton));
        leftOutButton.setBounds (bottom.removeFromRight (leftOutWidth));
        sizeLabel.setBounds (bottom);
    }

    // None, loading or failed: the sentence across the top half, and the bar or the buttons under it.
    auto below = getLocalBounds().withTrimmedTop (getHeight() / 2).reduced (Space::s, 0);
    loadBar->setBounds (below.removeFromTop (controlHeight));

    auto buttons = getLocalBounds().withTrimmedTop (getHeight() / 2).removeFromTop (controlHeight);
    const auto chooseWidth = bestWidth (chooseButton);
    const auto reloadWidth = reloadButton.isVisible() ? bestWidth (reloadButton) + Space::s : 0;
    const auto room = std::max (0, getWidth() - 2 * Space::s); // a dock a third as wide: the buttons narrow to fit
    const auto narrowed = chooseWidth + reloadWidth > room;
    buttons = buttons.withSizeKeepingCentre (std::min (chooseWidth + reloadWidth, room), controlHeight);

    if (reloadButton.isVisible())
    {
        reloadButton.setBounds (buttons.removeFromLeft (narrowed ? (buttons.getWidth() - Space::s) / 2 : reloadWidth - Space::s));
        buttons.removeFromLeft (Space::s);
    }

    chooseButton.setBounds (buttons);
}

void SamplerInstrumentView::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);

    if (message.isNotEmpty() && ! cardOpen)
    {
        g.setColour (shown.state == InstrumentInfo::State::failed ? p.text : p.textMuted);
        g.setFont (juce::FontOptions (TextSize::body));
        g.drawFittedText (message, getLocalBounds().removeFromTop (getHeight() / 2).reduced (Space::s, Space::xs),
                          juce::Justification::centredBottom, 4);
    }
}

void SamplerInstrumentView::paintOverChildren (juce::Graphics& g)
{
    // Over the map, which covers the part once an instrument is loaded (when another is most often dropped on it).
    if (dropping == Dropping::nothing)
        return;

    const auto& p = getPalette (*this);
    g.setColour (p.accent);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), getShapeCorner (*this, cornerRadius), 2.0f);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (dropping == Dropping::sound ? soundDropHint : dropHint, getLocalBounds().reduced (Space::s), juce::Justification::topRight,
                false);
}

bool SamplerInstrumentView::isDropping() const noexcept
{
    return dropping != Dropping::nothing;
}

bool SamplerInstrumentView::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && cardOpen)
    {
        closeCard();
        return true;
    }

    return false;
}

// What the sampler takes dropped (DeviceHandle::canTakeDroppedFile()), and nothing else lights it up: an SFZ file is the
// instrument; a sound file the sound, which the editor plays in the mode before Instrument (SamplerEditor::dropFile()).
void SamplerInstrumentView::setDropping (const juce::File& file)
{
    setDropping (isInstrumentFile (file) ? Dropping::instrument : Dropping::sound);
}

void SamplerInstrumentView::setDropping (Dropping now)
{
    if (dropping != now)
    {
        dropping = now;
        repaint();
    }
}

bool SamplerInstrumentView::isInterestedInDragSource (const SourceDetails& details)
{
    const auto file = getDraggedFile (details.description);
    return file.has_value() && device.canTakeDroppedFile (*file);
}

void SamplerInstrumentView::itemDragEnter (const SourceDetails& details)
{
    if (const auto file = getDraggedFile (details.description))
        setDropping (*file);
}

void SamplerInstrumentView::itemDragExit (const SourceDetails&)
{
    setDropping (Dropping::nothing);
}

void SamplerInstrumentView::itemDropped (const SourceDetails& details)
{
    setDropping (Dropping::nothing);

    if (const auto file = getDraggedFile (details.description); file.has_value() && drop != nullptr && drop (*file))
        markPlaced (details.description);
}

bool SamplerInstrumentView::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1 && device.canTakeDroppedFile (juce::File (files[0]));
}

void SamplerInstrumentView::fileDragEnter (const juce::StringArray& files, int, int)
{
    if (files.size() == 1)
        setDropping (juce::File (files[0]));
}

void SamplerInstrumentView::fileDragExit (const juce::StringArray&)
{
    setDropping (Dropping::nothing);
}

void SamplerInstrumentView::filesDropped (const juce::StringArray& files, int, int)
{
    setDropping (Dropping::nothing);

    if (drop != nullptr && files.size() == 1)
        drop (getRealPath (juce::File (files[0])));
}
} // namespace phazite::ui
