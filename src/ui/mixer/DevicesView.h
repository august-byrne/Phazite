// SPDX-License-Identifier: AGPL-3.0-or-later
// The Devices view (docs/design.md, section 9; roadmap steps 2.5 and 2.17), the editor dock's Instrument and Effects tabs,
// which it shows as two pages of the selected track's devices. Down its left side, a column with the channel's name, then
// its devices, then its modulators' and macros' chips (a click on one pops its editor out over the window, beside it). On
// the Instrument page the column holds the instrument's name, its Presets and its window's button (the owner, 2026-11-06:
// they took the whole width as a header), or a button that chooses one; on the Effects page, the effects one under
// another, as FL Studio's mixer stacks its slots, scrolled up and down when they are many (the owner, 2026-11-06: in a row,
// the more there were, the less room each had): each an on/off switch, its name (click to show it, right-click for its
// menu, drag to move it) and its mix; the one that shows, its Presets and its window's button under them (what a device's
// sidechain listens to is chosen inside it: ui/devices/SidechainMenus.h); with a button after them that adds an effect. A
// container is one of them, alone, as is an instrument container on the Instrument page (the owner, 2026-11-09: its chains
// and their devices under it made the column "very busy and cluttered"). Beside the column, the whole rest of the dock: the device that shows, whole (one of Phazite's own's editor;
// a plug-in's key knobs, its own controls being in its window), its editor's graphs narrowing, then its parts in pages
// where the dock is narrower, so that it shows without scrolling. A container shows its macros there, beside its chains
// side by side, each with its devices (ContainerEditor.h); a device of it clicked there shows beside the macros in their
// place, with where it is along their top: the container, its chain, then the device, the first two each a step back to
// the chains.
#pragma once

#include "DeviceSlots.h"
#include "ModulatorSlots.h"
#include "StripParts.h"
#include "model/project/ProjectContext.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/SectionHeader.h"
#include "ui/components/SightWatcher.h"

#include <map>
#include <memory>
#include <optional>

namespace phazite::ui
{
class CommandBridge;
class IconButton;

class DevicesView : public juce::Component,
                    public juce::DragAndDropContainer,
                    private ProjectContext::Listener,
                    private juce::ChangeListener,
                    private DisplayTicker::Display,
                    private juce::AsyncUpdater
{
public:
    DevicesView (CommandBridge&, ProjectContext&);
    ~DevicesView() override;

    // Shows a device's channel (MixerModel.h: getDeviceChannel()) on the device's page, the device beside the column. Until
    // another device or track is chosen, it follows the selection: the channel of the device selected, else the selected
    // track's, or the track live MIDI plays (getInspectedChannel()).
    void showDevice (DeviceID);

    // The channel shown: a track, or the master (an empty ID); nothing without a project.
    std::optional<TrackID> getChannel() const noexcept { return channel; }

    // A device's slot in the column, or nullptr if it isn't shown there (a container's devices are in its chains, beside the
    // column where it shows: ContainerEditor::findDevice()); for tests.
    juce::Component* findPanel (DeviceID) const;

    // What shows the device beside the column (an editor, a container's macros, a plug-in's key knobs), or nullptr.
    juce::Component* getShownBody() const;

    // The page shown: the instrument, or the effects (the editor dock's tab chooses it); and the one a device is on.
    enum class Page
    {
        instrument,
        effects
    };

    void showPage (Page);
    Page getPage() const noexcept { return page; }
    Page getPageOf (DeviceID) const;

    // Whether a device shows beside the column, whole, on the page shown: one does at a time, in its channel (one in a
    // container, beside the container's macros, in their chains' place; the container itself, its chains beside them),
    // remembered for the session, an effect on the Effects page, the instrument or a device of its instrument container on
    // the Instrument page; and none shows with false (the instrument, then, on the Instrument page). A container is open
    // while it or a device of it shows.
    bool isOpen (DeviceID) const;
    void setOpen (DeviceID, bool);

    // A device's Presets button, under its name while it shows (an instrument's always; a container's device's along the top
    // of its macros), was clicked: shows its presets' menu over the button (the app's browser does:
    // Browser::showDevicePresetMenu()).
    std::function<void (DeviceID, const juce::String& deviceName, juce::Component& target)> onShowPresets;

    // A drum sampler's Swap, in its editor, was clicked for a pad: the app's browser swaps its sound (Browser::startSwap()).
    std::function<void (DeviceID, int pad)> onSwap;

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override; // another theme: its colours in it

    // While a macro is dragged from a container here, the knobs it could modulate light up (Knob::showModulatorTargets()).
    void dragOperationStarted (const juce::DragAndDropTarget::SourceDetails&) override;
    void dragOperationEnded (const juce::DragAndDropTarget::SourceDetails&) override;

    struct Slot;
    struct DeviceList;
    struct Column;
    struct Body;
    struct ContainerFrame;

private:
    CommandBridge& commands;
    ProjectContext& context;
    std::optional<TrackID> channel;
    Page page = Page::effects;
    std::map<TrackID, DeviceID> shownEffects;         // the effect each channel shows, remembered for the session
    std::map<TrackID, DeviceID> shownInstrumentParts; // the device of each track's instrument container that shows, likewise

    juce::Label nameLabel, kindLabel; // the channel's
    juce::Viewport columnView;        // the column's devices and modulators, scrolled up and down when they don't fit
    std::unique_ptr<Column> column;
    juce::Viewport bodyView; // the device that shows, beside the column
    std::unique_ptr<Body> body;
    DeviceID bodyDevice;       // whose it is
    DeviceID bodyContainer;    // the container it showed it in (around it), or none
    bool bodyInWindow = false; // what it showed: that the device is in its window,
    bool bodyFrozen = false;   // that it is frozen
    juce::Label hint;          // with nothing to show: why, or what to do

    // While it can't be seen (its tab not chosen, the editor dock hidden), it makes nothing: the selected track's devices
    // and its instrument's whole editor were made at the keys' repeat rate while Up or Down was held in the playlist. It
    // notes that it is out of date, and catches up as it shows (isInSight(), SightWatcher.h), once the message that it shows
    // comes: the tab that shows it picks its page just after.
    bool stale = false;
    bool columnToTop = false; // then the column scrolled to its top, for another channel,
    DeviceID slotToReveal;    // or to a device's slot (showDevice())
    SightWatcher sight { *this, [this] { showWhereStale(); } };

    DeviceID getShownDevice() const; // the instrument (or a device of its instrument container), or the effect that shows
    std::optional<DeviceSlot> findDeviceSlot (DeviceID) const; // a device in the column, or in a container there
    void rememberShown (DeviceID, Page);                       // the device that shows on a page, for the channel shown
    void followSelection();                                    // shows the channel the selection points to
    void setChannel (std::optional<TrackID>);
    void refresh();        // the column's slots, and what shows beside it, as the song is now
    void showWhereStale(); // what changed while it couldn't be seen, once it can
    void revealSlot (DeviceID);
    void showBody(); // what shows the shown device, made again if that changed
    void showChannelName();
    void layOutBody();
    void showMenu (Slot&);
    void popOut (const DeviceSlot&);
    void select (const DeviceSlot&, const juce::ModifierKeys&);
    void showInstrumentButton();
    bool windowsChanged() const; // a device's window closed by itself since it showed

    void projectChanged() override;
    void songChanged (const SongChanges&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the selection changed
    void tick() override;                                            // the knobs' values and the windows, 15 a second
    void handleAsyncUpdate() override;                               // showWhereStale()'s
};
} // namespace phazite::ui
