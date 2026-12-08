// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SamplerInstrumentView.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "model/base/Numbers.h"
#include "model/devices/Sfz.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>

namespace phazite::ui
{
namespace
{
    using Region = InstrumentInfo::Region;
    using devices::SamplerInstrument;

    //==========================================================================
    // The words it shows, together (a strings table takes them later).
    constexpr const char* noneText = "Choose an SFZ file, or drag one here";
    constexpr const char* chooseText = "Choose an SFZ File...";
    constexpr const char* chooseTip = "Chooses an instrument's SFZ file for the sampler to play";
    constexpr const char* reloadText = "Reload";
    constexpr const char* reloadTip = "Reads the instrument's files again, as they are now on the disk";
    constexpr const char* leftOutTip = "Lists what the instrument says that Phazite leaves out, and why";
    constexpr const char* copyText = "Copy";
    constexpr const char* copyTip = "Copies the list, to paste into a message or a note";
    constexpr const char* closeText = "Close";
    constexpr const char* closeTip = "Closes the list and shows the instrument's map again";
    constexpr const char* cardTitle = "What the instrument left out";
    constexpr const char* cardTip = "What the instrument says that Phazite leaves out, by why; select it to copy a part";
    constexpr const char* mapTitle = "Instrument map";
    constexpr const char* loadBarTitle = "Instrument loading";
    constexpr const char* sizeTitle = "Instrument size";
    constexpr const char* messageTitle = "Instrument";
    constexpr const char* dropHint = "Drop it to play this instrument";
    constexpr const char* soundDropHint = "Drop it to play this sound in place of the instrument";

    juce::String counted (int count, const juce::String& one, const juce::String& many)
    {
        return withThousands (count) + " " + (count == 1 ? one : many);
    }

    juce::String quoted (const juce::String& text)
    {
        return "\"" + text + "\"";
    }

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
            return juce::String (megabytes / 1024.0, 1) + " GB";

        if (megabytes >= 10.0)
            return juce::String (juce::roundToInt (megabytes)) + " MB";

        if (megabytes >= 0.1)
            return juce::String (megabytes, 1) + " MB";

        return juce::String (juce::roundToInt ((double) bytes / 1024.0)) + " KB";
    }

    juce::String describeWhy (const InstrumentInfo& info)
    {
        const auto include = info.problemInclude;

        switch (info.problem)
        {
            case sfz::Problem::tooLarge:
                return "it's too large to read";
            case sfz::Problem::notText:
                return "it isn't text (it may be another kind of file, or text saved as UTF-16)";
            case sfz::Problem::includeRefused:
                return include.isNotEmpty() ? "it includes " + quoted (include) + ", a path Phazite doesn't follow"
                                            : juce::String ("it includes a file by a path Phazite doesn't follow");
            case sfz::Problem::fileMissing:
                return include.isNotEmpty() ? "it includes " + quoted (include) + ", which isn't there"
                                            : juce::String ("the file isn't there");
            case sfz::Problem::includeLoop:
                return include.isNotEmpty() ? "it includes itself, through " + quoted (include) : juce::String ("it includes itself");
            case sfz::Problem::includesTooDeep:
                return "its files include each other more than " + juce::String (sfz::Limits {}.mostIncludeDepth) + " deep";
            case sfz::Problem::stopped:
                return "its reading was stopped";
            case sfz::Problem::none:
                break;
        }

        return "it couldn't be read";
    }

    // A group of the card: its heading with its count, a sentence, and its lines.
    void addGroup (juce::String& text, const juce::String& heading, int count, const juce::String& sentence, const juce::StringArray& lines)
    {
        if (count <= 0)
            return;

        if (text.isNotEmpty())
            text << "\n\n";

        text << heading << " (" << withThousands (count) << ")\n" << sentence;

        for (const auto& line : lines)
            text << "\n    " << line;
    }

    juce::StringArray listNames (const std::vector<sfz::Counted>& names, int others)
    {
        juce::StringArray lines;

        for (const auto& name : names)
            lines.add (showable (name.name) + (name.count > 1 ? ", " + withThousands (name.count) + " times" : juce::String()));

        if (others > 0)
            lines.add ("and " + withThousands (others) + " more");

        return lines;
    }

    // Why regions were left out, each reason a sentence with its count, as a musician reads it.
    juce::StringArray listReasons (const InstrumentInfo& info)
    {
        juce::StringArray lines;
        const auto add = [&lines] (int count, const juce::String& one, const juce::String& many)
        {
            if (count > 0)
                lines.add (counted (count, one, many));
        };

        const auto& reader = info.leftOut;
        add (reader.noSample, "names no recording", "name no recording");
        add (reader.generated, "plays a sound another player makes itself (a sine or noise), which Phazite doesn't make",
             "play a sound another player makes itself (a sine or noise), which Phazite doesn't make");
        add (reader.pathRefused, "names its recording by a path Phazite doesn't follow",
             "name their recordings by a path Phazite doesn't follow");
        add (reader.trigger, "plays on what Phazite doesn't play it on: the first note of a phrase, a joined note or a controller",
             "play on what Phazite doesn't play them on: the first note of a phrase, a joined note or a controller");
        add (reader.emptyRange, "can never play: its keys, velocities or length leave nothing",
             "can never play: their keys, velocities or lengths leave nothing");
        add (reader.keyswitch, "plays only after a key switch Phazite doesn't play", "play only after a key switch Phazite doesn't play");
        add (reader.controller, "plays only where a controller is set otherwise than it starts",
             "play only where a controller is set otherwise than it starts");
        add (reader.beyondLimits, "comes past the most regions or recordings an instrument may have",
             "come past the most regions or recordings an instrument may have");

        const auto& loading = info.leftOutLoading;
        add (loading.notFound, "names a recording that wasn't found", "name recordings that weren't found");
        add (loading.notSound, "names a file that isn't a sound Phazite reads", "name files that aren't sounds Phazite reads");
        add (loading.tooLarge, "names a recording too large to hold in memory", "name recordings too large to hold in memory");
        add (loading.outsideFolder, "names a recording outside the instrument's folder", "name recordings outside the instrument's folder");
        add (loading.namesAlike, "names a recording two files match, their names differing only in capitals",
             "name recordings two files match, their names differing only in capitals");
        add (loading.startPastEnd, "starts past its recording's end", "start past their recordings' ends");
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

    auto sentence = quoted (info.name) + " couldn't be read: " + describeWhy (info);
    const auto where = info.problemFile.isNotEmpty() ? info.problemFile : showable (info.file.getFileName());

    if (info.problemLine > 0)
        sentence << " (" << where << ", line " << withThousands (info.problemLine) << ")";
    else if (info.problemFile.isNotEmpty())
        sentence << " (" << where << ")";

    return sentence + ".";
}

juce::String describeInstrumentLeftOut (const InstrumentInfo& info)
{
    juce::StringArray parts;
    const auto unread = (int) info.unread.size() + info.unreadOthers;
    const auto regions = info.leftOut.total() + info.leftOutLoading.total();

    if (unread > 0)
        parts.add (counted (unread, "setting", "settings") + " not read");

    if (regions > 0)
        parts.add (counted (regions, "region", "regions") + " left out");

    if (info.notFoundCount > 0)
        parts.add (counted (info.notFoundCount, "file", "files") + " not found");

    return parts.joinIntoString (", ");
}

juce::String describeInstrumentLeftOutCard (const InstrumentInfo& info)
{
    juce::String text;
    const auto unread = (int) info.unread.size() + info.unreadOthers;
    const auto atStart = (int) info.readAtStart.size() + info.readAtStartOthers;
    const auto regions = info.leftOut.total() + info.leftOutLoading.total();

    addGroup (text, "Settings not read", unread,
              "The instrument gives these settings (SFZ opcodes), which Phazite doesn't read: it may sound otherwise than in "
              "another player.",
              listNames (info.unread, info.unreadOthers));
    addGroup (text, "Settings read as they start", atStart,
              "These follow a controller, which nothing moves in Phazite but the sustain pedal: each is set once, where its "
              "controller starts.",
              listNames (info.readAtStart, info.readAtStartOthers));
    addGroup (text, "Regions left out", regions, "These regions don't play:", listReasons (info));

    juce::StringArray files (info.notFound.data(), (int) info.notFound.size());

    if (info.notFoundCount > (int) info.notFound.size())
        files.add ("and " + withThousands (info.notFoundCount - (int) info.notFound.size()) + " more");

    addGroup (text, "Files not found", info.notFoundCount, "These recordings aren't where the instrument says, from its folder:", files);
    return text;
}

juce::String describeInstrumentSize (const InstrumentInfo& info)
{
    return counted ((int) info.regions.size(), "region", "regions") + ", " + counted (info.recordings, "recording", "recordings") + ", "
           + describeBytes (info.bytes);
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

    auto text = counted ((int) info.regions.size(), "region", "regions") + " on " + counted ((int) keys.size(), "key", "keys") + " in "
                + counted ((int) most, "velocity layer", "velocity layers");

    if (releases > 0)
        text << ", " << counted (releases, "release sound", "release sounds");

    return text;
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
        graph::paintBackground (g, p, getLocalBounds().toFloat());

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

    juce::String getText() const { return withThousands (done) + " of " + counted (all, "file", "files") + " read"; }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        auto area = getLocalBounds().toFloat();
        const auto track = area.removeFromTop ((float) Space::s);
        g.setColour (p.surfaceRaised);
        g.fillRoundedRectangle (track, cornerRadius);
        g.setColour (p.accent);
        g.fillRoundedRectangle (track.withWidth (track.getWidth() * (float) done / (float) std::max (1, all)), cornerRadius);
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

    const auto button = [this] (juce::TextButton& b, const char* text, const char* tip)
    {
        b.setButtonText (text);
        b.setTitle (text);
        b.setTooltip (tip);
        addChildComponent (b);
    };

    button (chooseButton, chooseText, chooseTip);
    button (reloadButton, reloadText, reloadTip);
    button (leftOutButton, "", leftOutTip);
    button (copyButton, copyText, copyTip);
    button (closeButton, closeText, closeTip);
    chooseButton.onClick = [this]
    {
        if (choose != nullptr)
            choose();
    };
    reloadButton.onClick = [this] { device.reloadInstrument(); };
    leftOutButton.onClick = [this] { openCard(); };
    copyButton.onClick = [this] { juce::SystemClipboard::copyTextToClipboard (card.getText()); };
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
        return;

    const auto first = ! std::exchange (everAsked, true); // shown whatever it is: none is shown too
    shownLoads = loads;
    shownPath = path;
    ++asked;
    auto info = device.getInstrumentInfo();
    const auto changed = info.state != shown.state || info.filesDone != shown.filesDone || info.filesInAll != shown.filesInAll
                         || info.file != shown.file || info.problem != shown.problem || info.problemLine != shown.problemLine
                         || info.problemFile != shown.problemFile || info.problemInclude != shown.problemInclude
                         || info.recordings != shown.recordings || info.bytes != shown.bytes || ! sameRegions (info.regions, shown.regions)
                         || describeInstrumentLeftOutCard (info) != describeInstrumentLeftOutCard (shown);
    shown = std::move (info);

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
              : state == State::loading ? "Loading " + quoted (shown.name) + "..."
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
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), cornerRadius, 2.0f);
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
        drop (juce::File (files[0]));
}
} // namespace phazite::ui
