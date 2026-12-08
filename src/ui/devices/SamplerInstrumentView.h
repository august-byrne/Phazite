// SPDX-License-Identifier: AGPL-3.0-or-later
// The sampler's instrument, as its editor shows it in Instrument mode (SamplerEditor.h; docs/design/devices/sampler.md,
// "Its editor"), under the row of its modes, where the other modes draw their sound: with none, a sentence and a button to
// choose one; while it loads, a bar of its files read of how many in all, the rest of the editor usable meanwhile; once it
// failed, why, in a sentence with its file and line, with Reload and Choose beside it; once loaded, a map of its regions over
// a keyboard (the keys across, the velocities up, what plays as a key comes up or with the pedal in a thin band along the
// top), a line of how large it is, and a counted line of what it left out, which opens a card listing that in plain words
// (its text can be copied). A file dropped on it from the browser or Explorer is the editor's to put on: an SFZ file the
// instrument, another the sound, which plays in the mode before Instrument; held over it, an outline over the whole part
// (the map too) and a line that says which. What it shows is
// asked of the model again only when a load moved on somewhere (getInstrumentLoadsVersion()) or the sampler names another
// file, and the two counts that move as it plays at each tick alone, shown once one changed: nothing is worked out or
// repainted while nothing moves, and the map is drawn into a picture kept until the regions
// or its size change.
#pragma once

#include "model/devices/DeviceHandle.h"
#include "model/devices/SamplerInstrumentModel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>
#include <memory>

namespace phazite::ui
{
// The words it shows, each from what the model tells of the instrument. Why it couldn't be read, as a sentence with its
// file and line ("\"Grand\" couldn't be read: it includes \"parts/a.sfz\", which isn't there (Grand.sfz, line 2)."); the
// line of what it left out, counted ("3 settings not read, 12 regions left out, 2 files not found"; empty for nothing), with
// the notes the disk cut short and the recordings that couldn't be read as it played once there are any; the card that lists
// it by group, in plain words; how large it is ("412 regions, 96 recordings, 310 MB"; "428 regions, 226 recordings, 42 MB in
// memory, 73 MB on disk" once it reads recordings from the disk: their files' sizes); and its map for a screen reader ("412 regions on 88 keys
// in 8 velocity layers, 61 release sounds").
juce::String describeInstrumentProblem (const InstrumentInfo&);
juce::String describeInstrumentLeftOut (const InstrumentInfo&);
juce::String describeInstrumentLeftOutCard (const InstrumentInfo&);
juce::String describeInstrumentSize (const InstrumentInfo&);
juce::String describeInstrumentMap (const InstrumentInfo&);

class SamplerInstrumentView : public juce::Component,
                              public juce::DragAndDropTarget,
                              public juce::FileDragAndDropTarget
{
public:
    // choose: what Choose does (the editor's file chooser); drop: what a file dropped does (the editor's dropFile()),
    // returning whether it was put on.
    SamplerInstrumentView (const DeviceHandle&, std::function<void()> choose, std::function<bool (const juce::File&)> drop);
    ~SamplerInstrumentView() override;

    // Shows what changed: asks the model only once a load moved on or the sampler names another file (or `always`).
    void refresh (bool always = false);

    // What it shows now; and its parts, for tests and screen readers: the sentence (none, loading, failed), the load's bar,
    // the buttons, the map (and where a region is on it, in its own coordinates), the line of its size, the line of what
    // was left out and the card it opens.
    const InstrumentInfo& getShown() const noexcept;
    juce::String getMessage() const;
    juce::Component& getLoadBar() const;
    juce::Button& getChooseButton() const;
    juce::Button& getReloadButton() const;
    juce::Component& getMap() const;
    juce::Rectangle<float> getRegionArea (size_t region) const;
    juce::String getSizeText() const;
    juce::Button& getLeftOutButton() const;
    juce::TextEditor& getCard() const;
    juce::Button& getCopyButton() const;
    juce::Button& getCloseButton() const;

    bool isCardOpen() const noexcept { return cardOpen; }
    void openCard();
    void closeCard();

    // How many times its map was drawn into its picture, and how many times it asked the model what to show (for tests).
    int countMapsMade() const noexcept;
    int countAsked() const noexcept { return asked; }

    // Whether a file is held over it now, outlined.
    bool isDropping() const noexcept;

    void resized() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    class Map;
    class LoadBar;

    DeviceHandle device;
    std::function<void()> choose;
    std::function<bool (const juce::File&)> drop;
    InstrumentInfo shown;
    std::uint64_t shownLoads = 0;
    juce::String shownPath;           // DeviceHandle::getInstrumentPath(), as it was last asked
    InstrumentPlayCounts shownCounts; // the counts that move as it plays, as shown (DeviceHandle::getInstrumentPlayCounts())
    bool everAsked = false;
    int asked = 0;
    bool cardOpen = false;

    enum class Dropping
    {
        nothing,
        instrument, // an SFZ file held over it
        sound       // another file
    };

    Dropping dropping = Dropping::nothing;

    juce::String message;
    std::unique_ptr<LoadBar> loadBar;
    std::unique_ptr<Map> map;
    juce::TextButton chooseButton, reloadButton, leftOutButton, copyButton, closeButton;
    juce::Label sizeLabel;
    juce::TextEditor card;

    void show();
    void setDropping (const juce::File&);
    void setDropping (Dropping);
};
} // namespace phazite::ui
