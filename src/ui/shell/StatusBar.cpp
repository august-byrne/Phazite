// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StatusBar.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/TimelineModel.h"
#include "model/engine/AudioDevices.h"
#include "model/mixer/MixerModel.h"
#include "model/project/ProjectContents.h"
#include "model/transport/TransportModel.h"
#include "model/versions/VersionsModel.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include <PhaziteText/model-versions.h>
#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/ui-shell.h>
#include <PhaziteText/ui-versions.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace units = ::phazite::text::units;

namespace
{
    // 44100 as "44.1 kHz", 48000 as "48 kHz".
    juce::String formatSampleRate (double rate)
    {
        const auto kilohertz = rate / 1000.0;
        return units::kilohertz (juce::String (kilohertz, juce::approximatelyEqual (kilohertz, std::round (kilohertz)) ? 0 : 1));
    }

    // What is selected, in a few words: a time range by its bars ("Bars 5 to 8"); else notes, automation points, devices,
    // clips, sections or tracks, counted, one track by its name; nothing for nothing.
    juce::String describeSelection (const ProjectContext& context)
    {
        if (! context.hasProject())
            return {};

        if (const auto& range = context.getSongRange(); ! range.isEmpty())
        {
            const auto beats = range.getRange();
            const auto first = getBarAt (context, beats.getStart()) + 1;
            const auto last = std::max (first, getBarAt (context, beats.getEnd() - BeatDuration::fromBeats (1.0e-6)) + 1);
            return first == last ? juce::String (words::statusBar::range::oneBar (first))
                                 : juce::String (words::statusBar::range::bars (first, last));
        }

        namespace counted = words::statusBar::counted;
        namespace inspector = ::phazite::text::ui::mixer::inspector; // the counts it shares with the inspector

        const auto& selection = context.getSongSelection();

        if (const auto notes = selection.getNotes(); ! notes.empty())
            return inspector::notes::noteCount (notes.size());

        if (const auto points = selection.getSelectedAutomationPoints(); ! points.indices.empty())
            return inspector::automation::points (points.indices.size());

        if (const auto devices = selection.getDevices(); ! devices.empty())
            return counted::devices (devices.size());

        if (const auto clips = selection.getClips(); ! clips.empty())
            return inspector::clips::clipCount (clips.size());

        if (const auto sections = selection.getSections(); ! sections.empty())
            return counted::sections (sections.size());

        if (const auto tracks = selection.getTracks(); ! tracks.empty())
        {
            if (tracks.size() == 1)
                if (const auto channel = getChannel (context, tracks.front()))
                    return channel->name;

            return counted::tracks (tracks.size());
        }

        return {};
    }

    // "12 ms", to a millisecond, or a tenth under ten.
    juce::String formatMilliseconds (double seconds)
    {
        const auto milliseconds = seconds * 1000.0;
        return units::milliseconds (milliseconds < 10.0 ? juce::String (milliseconds, 1) : juce::String (juce::roundToInt (milliseconds)));
    }
} // namespace

//==============================================================================
// One of the bar's items: a short text, lit under the pointer where a click on it does something, and for something that
// takes a while, a bar of how far it has come after the text. What it says in full is its tooltip, which the hint bar
// shows too.
struct StatusBar::Item : public juce::Button
{
    enum class Emphasis
    {
        quiet,  // as it should be
        normal, // worth a look: changes not saved
        warning // needs the user: no audio output, the engine near its limit
    };

    explicit Item (const juce::String& title)
        : juce::Button (title)
    {
        setTitle (title);
        setMouseClickGrabsKeyboardFocus (false);
    }

    void show (const juce::String& shown, Emphasis shownEmphasis)
    {
        if (shown == getButtonText() && shownEmphasis == emphasis)
            return;

        emphasis = shownEmphasis;
        setButtonText (shown);
        setTitle (shown); // what screen readers say
        repaint();
    }

    // How far something has come, from 0 to 1, as a bar after the text; or no bar.
    void showProgress (std::optional<double> shown)
    {
        if (shown.has_value() == progress.has_value() && (! shown.has_value() || juce::exactlyEqual (*shown, *progress)))
            return;

        progress = shown;
        repaint();
    }

    // An icon before its text, as VS Code's status bar items have.
    void setIcon (Icon shownIcon)
    {
        icon = std::make_unique<TintedIcon> (shownIcon);
        measured = false;
        repaint();
    }

    juce::Font getFont() const { return LookAndFeel::getNumberFont (TextSize::small); }

    int getWidthFor (const juce::String& shown) const
    {
        return (int) std::ceil (juce::GlyphArrangement::getStringWidth (getFont(), shown)) + 2 * Space::s
               + (icon != nullptr ? Shell::statusIconSize + Space::xs : 0)
               + (progress.has_value() ? Shell::statusProgressWidth + Space::s : 0);
    }

    // Its text's width, measured once for each text: the bar asks several times a second whether an item's width changed,
    // and measuring shapes the text.
    int getPreferredWidth() const
    {
        if (! measured || measuredText != getButtonText() || measuredWithProgress != progress.has_value())
        {
            measuredText = getButtonText();
            measuredWithProgress = progress.has_value();
            measuredWidth = getWidthFor (measuredText);
            measured = true;
        }

        return measuredWidth;
    }

    void lookAndFeelChanged() override
    {
        juce::Button::lookAndFeelChanged();
        measured = false; // another font, maybe
    }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        const auto& p = getPalette (*this);
        const auto pill =
            getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth() - (float) Space::xs, (float) Shell::statusItemHeight);

        // Switched on (Low Latency): washed in its edge, as a switch that is on is (isDrawnAsSwitch()), so that it shows from afar.
        const auto on = getToggleState();

        if (on)
        {
            g.setColour (p.switchedOn);
            g.fillRoundedRectangle (pill, cornerRadius);
            g.setColour (p.switchedOnEdge);
            g.drawRoundedRectangle (pill.reduced (0.5f), cornerRadius, 1.0f);
        }

        // As VS Code's status bar items: a rounded pill under the pointer, as tall as the items, a little in from its sides.
        if ((isHighlighted || isDown) && onClick != nullptr)
        {
            g.setColour (isDown ? p.selected : p.hover);
            g.fillRoundedRectangle (pill, cornerRadius);
        }

        auto area = getLocalBounds().reduced (Space::s, 0);
        const auto ink = on                              ? p.switchedOnInk
                         : emphasis == Emphasis::warning ? p.warning
                         : emphasis == Emphasis::normal  ? p.text
                                                         : p.textMuted;

        if (icon != nullptr)
        {
            icon->draw (g,
                        area.removeFromLeft (Shell::statusIconSize)
                            .toFloat()
                            .withSizeKeepingCentre ((float) Shell::statusIconSize, (float) Shell::statusIconSize),
                        ink);
            area.removeFromLeft (Space::xs);
        }

        if (progress.has_value())
        {
            const auto bar = area.removeFromRight (Shell::statusProgressWidth)
                                 .toFloat()
                                 .withSizeKeepingCentre ((float) Shell::statusProgressWidth, (float) Shell::statusProgressHeight);
            area.removeFromRight (Space::s);
            const auto corner = bar.getHeight() / 2.0f;
            g.setColour (p.background);
            g.fillRoundedRectangle (bar, corner);
            g.setColour (p.accent);
            g.fillRoundedRectangle (bar.withWidth (std::max (bar.getHeight(), bar.getWidth() * (float) *progress)), corner);
        }

        g.setColour (ink);
        g.setFont (getFont());
        g.drawText (getButtonText(), area, juce::Justification::centred, false);
    }

    Emphasis emphasis = Emphasis::quiet;
    std::optional<double> progress;

private:
    std::unique_ptr<TintedIcon> icon;
    mutable juce::String measuredText;
    mutable int measuredWidth = 0;
    mutable bool measured = false, measuredWithProgress = false;
};

//==============================================================================
StatusBar::StatusBar (EngineContext& e, CommandBridge& bridge, ProjectContext& c)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 4.0),
      engine (e),
      commands (bridge),
      context (c),
      saveItem (std::make_unique<Item> (words::statusBar::texts::saved)),
      branchItem (std::make_unique<Item> (words::statusBar::texts::branch)),
      selectionItem (std::make_unique<Item> (words::statusBar::texts::selection)),
      midiItem (std::make_unique<Item> (words::statusBar::texts::midi)),
      renderItem (std::make_unique<Item> (words::statusBar::texts::stretching)),
      pluginsItem (std::make_unique<Item> (words::statusBar::texts::plugInsLoading)),
      delayItem (std::make_unique<Item> (words::statusBar::texts::delayCompensation)),
      audioItem (std::make_unique<Item> (words::statusBar::texts::audioOutput)),
      lowLatencyItem (std::make_unique<Item> (words::statusBar::texts::lowLatency)),
      cpuItem (std::make_unique<Item> (words::statusBar::texts::cpu))
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::statusBar::titles::statusBar);
    saveItem->onClick = [this] { commands.invoke ("project.save"); };
    branchItem->onClick = [this] { commands.invoke ("version.pickBranch"); };
    midiItem->onClick = [this] { commands.invoke ("options.midiSettings"); };
    delayItem->onClick = [this] { commands.invoke ("options.audioSettings"); };
    audioItem->onClick = [this] { commands.invoke ("options.audioSettings"); };
    lowLatencyItem->setIcon (Icon::lowLatency);
    lowLatencyItem->show (words::statusBar::texts::lowLatency, Item::Emphasis::quiet);
    lowLatencyItem->onClick = [this]
    {
        commands.invoke ("transport.lowLatency");
        showLowLatency();
    };
    selectionItem->setTooltip (words::statusBar::tooltips::whatIsSelectedIn);
    renderItem->setTooltip (words::statusBar::tooltips::audioClipsThatFollow);
    pluginsItem->setTooltip (words::statusBar::tooltips::thisProjectsPlugIns);
    cpuItem->setTooltip (words::statusBar::tooltips::howMuchOfThe);

    addAndMakeVisible (hintBar);

    for (auto* item :
         { saveItem.get(), branchItem.get(), selectionItem.get(), midiItem.get(), renderItem.get(), pluginsItem.get(), delayItem.get() })
        addChildComponent (*item);

    addAndMakeVisible (*audioItem);
    addAndMakeVisible (*lowLatencyItem);
    addAndMakeVisible (*cpuItem);

    context.addListener (this);
    context.getSongSelection().addChangeListener (this);
    context.getSongRange().addChangeListener (this);
    commands.getRegistry().addListener (this);

    showAudioOutput (engine.getAudioOutput());
    showSelection();
    showBranch();
    refreshTooltips();
    tick();
}

void StatusBar::refreshTooltips()
{
    const auto on = engine.isLowLatency();
    lowLatencyItem->setTooltip (withShortcut (
        commands, on ? juce::String (words::statusBar::lowLatency::tipOn) : juce::String (words::statusBar::lowLatency::tipOff),
        "transport.lowLatency"));
}

void StatusBar::showLowLatency()
{
    // Its command needs a song: without one it neither lights under the pointer nor takes a click.
    if (const auto open = context.hasProject(); lowLatencyItem->isEnabled() != open)
        lowLatencyItem->setEnabled (open);

    // Lit while on, and said so to screen readers.
    const auto on = engine.isLowLatency();

    if (std::exchange (shownLowLatency, on ? 1 : 0) == (on ? 1 : 0))
        return;

    lowLatencyItem->setToggleState (on, juce::dontSendNotification);
    lowLatencyItem->setTitle (on ? words::statusBar::lowLatency::titleOn : words::statusBar::lowLatency::titleOff);
    refreshTooltips();
    lowLatencyItem->repaint();
}

juce::Button& StatusBar::getLowLatencySwitch() noexcept
{
    return *lowLatencyItem;
}

StatusBar::~StatusBar()
{
    commands.getRegistry().removeListener (this);
    context.getSongRange().removeChangeListener (this);
    context.getSongSelection().removeChangeListener (this);
    context.removeListener (this);
}

void StatusBar::commandInvoked (const Command& command)
{
    // What a command that changed the project made that its name doesn't say, in the hint bar.
    if (command.undoTarget == nullptr)
        return;

    if (const auto outcome = takeCommandOutcome(); outcome.isNotEmpty())
        hintBar.showOutcome (outcome);
}

void StatusBar::showSaveState (SaveState state, std::optional<juce::Time> lastAutosave, bool autosaveFailed)
{
    using Emphasis = Item::Emphasis;
    saveItem->setVisible (state != SaveState::none);

    if (autosaveFailed && (state == SaveState::unsaved || state == SaveState::neverSaved))
    {
        saveItem->show (words::statusBar::texts::autosaveFailed, Emphasis::warning);
        saveItem->setTooltip (withShortcut (commands, words::statusBar::texts::phaziteCouldntSaveYour, "project.save"));
        resized();
        return;
    }

    // How long ago the changes were autosaved, in whole minutes, which the window brings up to date once a second.
    namespace said = words::statusBar::save;
    juce::String autosaved;

    if (lastAutosave.has_value())
    {
        // "just now" as the versions say it, "5 min ago" as the lost versions' rows say it.
        namespace when = words::statusBar::autosavedWhen;
        const auto minutes = (int) (juce::Time::getCurrentTime() - *lastAutosave).inMinutes();
        autosaved = minutes < 1    ? juce::String (::phazite::text::model::versions::ago::justNow)
                    : minutes < 60 ? juce::String (::phazite::text::ui::versions::branchPicker::times::ago (units::minutes (minutes)))
                                   : juce::String (when::overAnHour);
    }

    switch (state)
    {
        case SaveState::saved:
            saveItem->show (words::statusBar::texts::saved, Emphasis::quiet);
            saveItem->setTooltip (words::statusBar::tooltips::everyChangeIsSaved);
            break;
        case SaveState::unsaved:
            saveItem->show (autosaved.isEmpty() ? juce::String (words::statusBar::texts::unsavedChanges)
                                                : juce::String (said::unsavedAutosaved (autosaved)),
                            Emphasis::normal);
            saveItem->setTooltip (
                withShortcut (commands, autosaved.isEmpty() ? juce::String (said::unsavedTip) : juce::String (said::unsavedTipAutosaved),
                              "project.save"));
            break;
        case SaveState::neverSaved:
            saveItem->show (autosaved.isEmpty() ? juce::String (words::statusBar::texts::notSavedYet)
                                                : juce::String (said::neverSavedAutosaved (autosaved)),
                            Emphasis::normal);
            saveItem->setTooltip (withShortcut (
                commands, autosaved.isEmpty() ? juce::String (said::neverSavedTip) : juce::String (said::neverSavedTipAutosaved),
                "project.save"));
            break;
        case SaveState::none:
        default:
            break;
    }

    resized();
}

void StatusBar::showAudioOutput (const EngineContext::AudioOutput& output)
{
    using Emphasis = Item::Emphasis;

    if (! output.isOpen)
    {
        audioItem->show (words::statusBar::texts::noAudioOutput, Emphasis::warning);
        audioItem->setTooltip (words::statusBar::tooltips::nothingCanBeHeard);
    }
    else
    {
        // "48 kHz · 10 ms": how late what is played comes out of the device, as its driver reports, Bluetooth's own delay
        // on top.
        namespace said = words::statusBar::output;
        const auto delay = juce::String (units::milliseconds (juce::roundToInt (output.latencySeconds * 1000.0)));
        const auto rate = formatSampleRate (output.sampleRate);

        if (output.isBluetooth)
        {
            audioItem->show (said::shownBluetooth (rate, delay), Emphasis::warning);
            audioItem->setTooltip (said::tipBluetooth (output.bufferSamples, output.name, output.type, delay,
                                                       units::milliseconds (units::range (bluetoothDelayLeast, bluetoothDelayMost))));
        }
        else
        {
            audioItem->show (said::shown (rate, delay), Emphasis::quiet);
            audioItem->setTooltip (said::tip (output.bufferSamples, output.name, output.type, delay));
        }
    }

    resized();
}

void StatusBar::showBranch()
{
    // The branch the song is on, once the project has a version (docs/design/versions.md), marked with a star while the song has
    // changes since its last version, as VS Code marks one; a click opens the branch picker.
    const auto branch = getCurrentBranch (context);
    const auto wasVisible = branchItem->isVisible();
    const auto oldWidth = branchItem->getPreferredWidth();
    branchItem->setVisible (branch.has_value());

    // While a version is open in the song's place, it says so, seen with the Versions view closed: "main* · Looking at "Verse 2"
    // (3 days ago)".
    if (branch.has_value())
    {
        const auto changed = hasChangesSinceLastVersion (context);
        const auto looking = describeOpenVersion (context);
        namespace said = words::statusBar::branch;
        const auto shown = looking.isNotEmpty() ? juce::String (changed ? said::changedLooking (branch->name, looking)
                                                                        : said::looking (branch->name, looking))
                           : changed            ? juce::String (said::changed (branch->name))
                                                : branch->name;
        branchItem->show (shown, looking.isNotEmpty() ? Item::Emphasis::normal : Item::Emphasis::quiet);
        branchItem->setTooltip (
            looking.isNotEmpty()
                ? withShortcut (commands, said::lookingTip (looking, getCommandName (commands, "version.backToNow")), "version.compare")
                : withShortcut (commands, changed ? juce::String (said::changedTip) : juce::String (said::tip), "version.pickBranch"));
    }

    if (wasVisible != branchItem->isVisible() || oldWidth != branchItem->getPreferredWidth())
        resized();
}

void StatusBar::showSelection()
{
    const auto text = describeSelection (context);
    const auto wasVisible = selectionItem->isVisible();
    selectionItem->setVisible (text.isNotEmpty());
    const auto oldWidth = selectionItem->getPreferredWidth();
    selectionItem->show (text, Item::Emphasis::quiet);

    if (wasVisible != selectionItem->isVisible() || oldWidth != selectionItem->getPreferredWidth())
        resized();
}

// "MIDI → Bass": the track what is played on a MIDI keyboard or the computer keyboard goes to, and records onto.
void StatusBar::showMidi()
{
    const auto track = context.hasProject() ? getLiveMidiTrack (context) : TrackID();
    const auto channel = track.isValid() ? getChannel (context, track) : std::nullopt;
    const auto wasVisible = midiItem->isVisible();
    const auto oldWidth = midiItem->getPreferredWidth();
    midiItem->setVisible (context.hasProject());

    if (channel.has_value())
    {
        midiItem->show (words::statusBar::midi::toTrack (channel->name), Item::Emphasis::quiet);
        midiItem->setTooltip (words::statusBar::midi::toTrackTip (channel->name));
    }
    else
    {
        midiItem->show (words::statusBar::midi::noTrack, Item::Emphasis::quiet);
        midiItem->setTooltip (words::statusBar::midi::noTrackTip);
    }

    if (wasVisible != midiItem->isVisible() || oldWidth != midiItem->getPreferredWidth())
        resized();
}

// "Stretching 2 clips" and a bar, while clips are being rendered in the background (model/arrangement/AudioClipModel.h).
void StatusBar::showRenders()
{
    const auto progress = getClipRenderProgress (context);
    const auto wasVisible = renderItem->isVisible();
    const auto oldWidth = renderItem->getPreferredWidth();
    renderItem->setVisible (progress.renders > 0);

    if (progress.renders > 0)
    {
        const auto percent = juce::roundToInt (progress.done * 100.0);
        renderItem->show (words::statusBar::renders::shown (progress.renders), Item::Emphasis::normal);
        renderItem->showProgress (percent / 100.0);
        renderItem->setTitle (words::statusBar::renders::title (renderItem->getButtonText(), units::percent (percent)));
    }
    else
    {
        renderItem->showProgress (std::nullopt);
    }

    if (wasVisible != renderItem->isVisible() || oldWidth != renderItem->getPreferredWidth())
        resized();
}

// "Loading 2 plug-ins", while the project's plug-ins load in the background (model/project/ProjectContents.h); nothing once
// none does. Read at the ticks, as the renders are: what the plug-ins' loading tells reaches no view as a change of the song.
void StatusBar::showPluginsLoading()
{
    const auto loading = context.hasProject() ? countPluginsLoading (context) : 0;
    const auto wasVisible = pluginsItem->isVisible();
    const auto oldWidth = pluginsItem->getPreferredWidth();
    pluginsItem->setVisible (loading > 0);

    if (loading > 0)
        pluginsItem->show (words::statusBar::pluginsLoading (loading), Item::Emphasis::normal);

    if (wasVisible != pluginsItem->isVisible() || oldWidth != pluginsItem->getPreferredWidth())
        resized();
}

// "Delay comp. 12 ms": how late the song plays so that every track lines up with the devices that look ahead, when it
// does (MixerModel.h); what is played live comes out as late.
void StatusBar::showDelay()
{
    polledDelay = context.hasProject() ? getEngineDelaySeconds (context) : 0.0;
    polledLowLatency = engine.isLowLatency();
    const auto compensation = context.hasProject() ? getDelayCompensation (context) : DelayCompensation();
    const auto shown = compensation.seconds >= 0.0005;
    const auto wasVisible = delayItem->isVisible();
    const auto oldWidth = delayItem->getPreferredWidth();
    delayItem->setVisible (shown);

    if (shown)
    {
        const auto delay = formatMilliseconds (compensation.seconds);
        const auto lowLatency = getCommandName (commands, "transport.lowLatency");
        juce::StringArray devices;

        for (const auto& [name, seconds] : compensation.devices)
            devices.add (words::shared::lateDevice (name, formatMilliseconds (seconds)));

        delayItem->show (words::statusBar::delay::shown (delay), Item::Emphasis::quiet);
        delayItem->setTooltip (devices.isEmpty()
                                   ? juce::String (words::statusBar::delay::tip (delay, lowLatency))
                                   : juce::String (words::statusBar::delay::tipWithDevices (delay, text::joinList (devices), lowLatency)));
    }

    if (wasVisible != delayItem->isVisible() || oldWidth != delayItem->getPreferredWidth())
        resized();
}

juce::String StatusBar::getSaveText() const
{
    return saveItem->isVisible() ? saveItem->getButtonText() : juce::String();
}

juce::String StatusBar::getBranchText() const
{
    return branchItem->isVisible() ? branchItem->getButtonText() : juce::String();
}

juce::String StatusBar::getSelectionText() const
{
    return selectionItem->isVisible() ? selectionItem->getButtonText() : juce::String();
}

juce::String StatusBar::getMidiText() const
{
    return midiItem->isVisible() ? midiItem->getButtonText() : juce::String();
}

juce::String StatusBar::getRenderText() const
{
    return renderItem->isVisible() ? renderItem->getButtonText() : juce::String();
}

juce::String StatusBar::getPluginsLoadingText() const
{
    return pluginsItem->isVisible() ? pluginsItem->getButtonText() : juce::String();
}

double StatusBar::getRenderProgress() const
{
    return renderItem->progress.value_or (0.0);
}

juce::String StatusBar::getDelayText() const
{
    return delayItem->isVisible() ? delayItem->getButtonText() : juce::String();
}

juce::String StatusBar::getAudioText() const
{
    return audioItem->getButtonText();
}

juce::String StatusBar::getCpuText() const
{
    return cpuItem->getButtonText();
}

void StatusBar::projectChanged()
{
    showSelection();
    showBranch();
    showDelay();
    tick();
}

void StatusBar::songChanged (const SongChanges& changes)
{
    if (changes.tracks)
        showSelection(); // a selected track renamed

    if (changes.tracks || changes.devices)
    {
        showMidi();
        showDelay();
    }
}

void StatusBar::changeListenerCallback (juce::ChangeBroadcaster*)
{
    showSelection();
    showMidi(); // live MIDI follows the selected track
}

void StatusBar::tick()
{
    showRenders();
    showPluginsLoading();
    showMidi();
    showLowLatency(); // switched by its key too

    // The delay is worked out as the song's tracks and devices change (songChanged()), which goes through the song; here
    // only once what the engine waits has changed without them, or Low Latency was switched.
    if (polledLowLatency != engine.isLowLatency()
        || ! juce::exactlyEqual (polledDelay, context.hasProject() ? getEngineDelaySeconds (context) : 0.0))
        showDelay();

    const auto percent = juce::roundToInt (engine.getCpuUsage() * 100.0);

    if (percent == shownCpu)
        return;

    shownCpu = percent;
    cpuItem->show (words::statusBar::cpu (units::percent (percent)),
                   percent >= Shell::busyCpuPercent ? Item::Emphasis::warning : Item::Emphasis::quiet);
}

void StatusBar::paint (juce::Graphics& g)
{
    // On the window's frame, as VS Code's status bar in its Modern UI, without a line above it.
    g.fillAll (getPalette (*this).surface);
}

void StatusBar::resized()
{
    // The CPU as wide as it is at its widest, so that the others don't move as it changes. A little in from the window's sides,
    // as the panels' cards are.
    auto area = getLocalBounds().reduced (Shell::cardGap, 0);
    cpuItem->setBounds (area.removeFromRight (cpuItem->getWidthFor (words::statusBar::cpu (units::percent (100)))));
    lowLatencyItem->setBounds (area.removeFromRight (lowLatencyItem->getPreferredWidth()));
    audioItem->setBounds (area.removeFromRight (audioItem->getPreferredWidth()));

    // The others as they fit, leaving the hints room: what is selected goes first, then where MIDI goes, the delay
    // compensation, the renders and, last, the plug-ins still loading (while they load, the song is silent where they are);
    // whether the project is saved stays.
    Item* const optional[] = { pluginsItem.get(), renderItem.get(), delayItem.get(), midiItem.get(),
                               selectionItem.get() }; // most needed first
    auto room = area.getWidth() - Shell::statusHintsMinimumWidth - (saveItem->isVisible() ? saveItem->getPreferredWidth() : 0)
                - (branchItem->isVisible() ? branchItem->getPreferredWidth() : 0);
    std::vector<Item*> fitting;

    for (auto* item : optional)
    {
        if (! item->isVisible())
            continue;

        if (item->getPreferredWidth() <= room)
        {
            room -= item->getPreferredWidth();
            fitting.push_back (item);
        }
        else if (item == pluginsItem.get())
        {
            break; // too narrow for the plug-ins loading: none less needed shows (a short selection would fit where it doesn't)
        }
    }

    const auto fits = [&fitting] (Item* item) { return std::find (fitting.begin(), fitting.end(), item) != fitting.end(); };

    for (auto* item : { delayItem.get(), renderItem.get(), pluginsItem.get() })
        item->setBounds (fits (item) ? area.removeFromRight (item->getPreferredWidth()) : juce::Rectangle<int>());

    for (auto* item : { saveItem.get(), branchItem.get(), selectionItem.get(), midiItem.get() })
        if (item == saveItem.get() || item == branchItem.get() ? item->isVisible() : fits (item))
            item->setBounds (area.removeFromLeft (item->getPreferredWidth()));
        else
            item->setBounds ({});

    hintBar.setBounds (area);
}
} // namespace phazite::ui
