// SPDX-License-Identifier: AGPL-3.0-or-later
// The Devices view (docs/design.md, section 9; roadmap steps 2.5 and 2.17), the lower panel's Devices tab: one channel's
// devices, of the lower panel's one track, the clip editor's too (model/mixer/MixerModel.h: getShownChannel()), which the
// playlist's headers and the mixer's strips light and its area's tab row names (ui/shell/Panels.h), so the view itself
// doesn't name it (the owner, 2026-12-04: its name and kind atop the column, and a tab each for the instrument and the
// effects, said what the tracks already show). Down its left side, a
// column of the channel's whole chain, scrolled up and down when it is long: the instrument (a track's: its line, or a
// button that chooses one), then the effects one under another, as FL Studio's mixer stacks its slots (the owner,
// 2026-11-06: in a row, the more there were, the less room each had): each an on/off switch, its name (click to show it,
// right-click for its menu, drag to move it) and its mix; the one that shows, its Presets and its window's button under
// them (what a device's sidechain listens to is chosen inside it: ui/devices/SidechainMenus.h); with a button after them
// that adds an effect; then, under a line with their name, the modulators' and macros' chips (a click on one pops its
// editor out over the window, beside it). A container is one line, alone, as is an instrument container (the owner,
// 2026-11-09: its chains and their devices under it made the column "very busy and cluttered"). Beside the column, the whole rest of the dock: the device that shows, whole (one of Phazite's own's editor;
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
#include "ui/components/SightWatcher.h"
#include "ui/input/DropScroll.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>

namespace phazite::ui
{
class CommandBridge;
class IconButton;
class ToolRow;

class DevicesView : public juce::Component,
                    public juce::DragAndDropContainer,
                    public FilesPassOver,
                    private ProjectContext::Listener,
                    private juce::ChangeListener,
                    private DisplayTicker::Display,
                    private juce::AsyncUpdater
{
public:
    DevicesView (CommandBridge&, ProjectContext&);
    ~DevicesView() override;

    // Shows a device's channel (MixerModel.h: getDeviceChannel()), the device beside the column. Otherwise it shows the lower
    // panel's track (getShownChannel(), the clip editor's too): a selected device's channel, the track of the clip the clip
    // editor edits, a selected track, or the one the panel kept.
    void showDevice (DeviceID);

    // The channel shown: a track, or the master (an empty ID); nothing without a project. Told once it shows another.
    std::optional<TrackID> getChannel() const noexcept { return channel; }
    std::function<void()> onChannelChanged;

    // A device's slot in the column, or nullptr if it isn't shown there (a container's devices are in its chains, beside the
    // column where it shows: ContainerEditor::findDevice()); for tests.
    juce::Component* findPanel (DeviceID) const;

    // What shows the device beside the column (an editor, a container's macros, a plug-in's key knobs), or nullptr.
    juce::Component* getShownBody() const;

    // The shown editor's header (DeviceEditorBase::moveHeaderToRow()), which its area shows in its tab row, right of the
    // column's line that runs on up through it, each control over the editor it changes; nullptr where the device shown has
    // none (the EQ, a plug-in, a container's chains) or none shows. Told once another shows, or none (onHeaderChanged).
    // And where the editor's content starts, across: where the row starts.
    ToolRow* getHeaderRow() const;
    std::optional<int> getHeaderLeft() const;
    std::function<void()> onHeaderChanged;

    // The column's width: its own, or the room its area's tabs take over it where that is wider (another language, a larger
    // text), so that its line, which runs on up through the tab row (ui/shell/Panels.h), never crosses them. Where its line
    // is, and the mark beside the shown device's line in the column on it, facing the editor, as a list of tabs down a column
    // marks the one in front: as tall as that line's card, in the text colour; empty while none shows (for tests).
    void setLeastColumnWidth (int);
    int getColumnWidth() const noexcept;
    juce::Rectangle<int> getColumnLine() const;
    juce::Rectangle<int> getShownMark() const noexcept { return mark; }

    // Whether a device shows beside the column, whole: one does at a time, in its channel (one in a container, beside the
    // container's macros, in their chains' place; the container itself, its chains beside them), remembered for each channel
    // for the session; until one was chosen there, a track's instrument, or else the channel's first effect that isn't a
    // plug-in (a plug-in shows when chosen); and none shows with false. A container is open while it or a device of it
    // shows.
    bool isOpen (DeviceID) const;
    void setOpen (DeviceID, bool);

    // A device's Presets button, under its name while it shows (a container's device's along the top of its macros), was
    // clicked: shows its presets' menu over the button (the app's browser does:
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

    // The lower panel's track as it followed it last (followSelection()), which a device shown by showDevice() leaves.
    std::optional<TrackID> followed;
    std::map<TrackID, DeviceID> shownDevices; // the device each channel shows (none: an invalid ID), remembered for the session

    // The column's devices and modulators, scrolled up and down when they don't fit: the mark beside the shown device's line
    // follows it.
    struct ColumnView : public juce::Viewport
    {
        std::function<void()> onScrolled;
        void visibleAreaChanged (const juce::Rectangle<int>&) override;
    };

    ColumnView columnView;
    std::unique_ptr<Column> column;
    juce::Viewport bodyView; // the device that shows, beside the column
    std::unique_ptr<Body> body;
    DeviceID bodyDevice;       // whose it is
    DeviceID bodyContainer;    // the container it showed it in (around it), or none
    bool bodyInWindow = false; // what it showed: that the device is in its window,
    bool bodyFrozen = false;   // that it is frozen
    juce::Label hint;          // with nothing to show: why, or what to do
    int leastColumnWidth = 0;  // setLeastColumnWidth()'s
    juce::Rectangle<int> mark; // beside the shown device's line, on the column's line (getShownMark())

    // While it can't be seen (its tab not chosen, the editor dock hidden), it makes nothing: the selected track's devices
    // and its instrument's whole editor were made at the keys' repeat rate while Up or Down was held in the playlist. It
    // notes that it is out of date, and catches up as it shows (isInSight(), SightWatcher.h), once the message that it shows
    // comes.
    bool stale = false;
    bool columnToTop = false; // then the column scrolled to its top, for another channel,
    DeviceID slotToReveal;    // or to a device's slot (showDevice())
    SightWatcher sight { *this, [this] { showWhereStale(); } };

    DeviceID getShownDevice() const;                           // the device that shows beside the column, or none
    std::optional<DeviceSlot> findDeviceSlot (DeviceID) const; // a device in the column, or in a container there
    void rememberShown (DeviceID);                             // the device that shows, for the channel shown
    void followSelection();                                    // shows the lower panel's track (getShownChannel())
    void setChannel (std::optional<TrackID>);
    void refresh();        // the column's slots, and what shows beside it, as the song is now
    void showWhereStale(); // what changed while it couldn't be seen, once it can
    void revealSlot (DeviceID);
    void showBody();        // what shows the shown device, made again if that changed
    void describeChannel(); // whose devices these are, as a screen reader hears it
    void layOutBody();
    void placeMark();                  // the mark beside the shown device's line, where that line is now
    std::optional<int> toldHeaderLeft; // getHeaderLeft() as onHeaderChanged told it last
    void tellHeaderChanged();          // onHeaderChanged, and where the header's left is now
    void tellIfHeaderMoved();          // the same, where the editor moved across since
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
