// SPDX-License-Identifier: AGPL-3.0-or-later
// The Amp's editor (devices/amp/Amp.h). The two files it plays through, one over the other, are the device: the Capture of an
// amp and the Cabinet's response, each a row with its name, on the button that chooses another, and a button that takes it off,
// over a line of what it is: for a capture the gear, who made it and what the file says of its tone, and under that its rate
// and how far it is behind where that isn't the engine's; for a cabinet its length. With none, the button says Choose... over
// what to drop there; with a file that can't be read any more, the line says that. The Cabinet's switch is at its title.
//
// A file dropped anywhere on the editor goes where its kind belongs: a capture (.nam), which the browser doesn't list, to
// the Capture, a sound file to the Cabinet, whose row is outlined while the file is held over the editor, so that nobody
// has to aim.
//
// Before the files, as the sound meets them, the Gain, large, over the Gate, whose bar shows how loud the guitar comes in
// against the Threshold, lit while the gate is open, so that the Threshold is set by looking between the hum and the
// quietest note. After them the Tone, over the Output.
#pragma once

#include "DeviceEditorBase.h"
#include "ui/components/DisplayTicker.h"

#include <cstdint>
#include <memory>

namespace phazite::devices::amp
{
class Capture;
} // namespace phazite::devices::amp

namespace phazite::ui
{
class AmpEditor : public DeviceEditorBase,
                  public juce::DragAndDropTarget,
                  public juce::FileDragAndDropTarget,
                  private DisplayTicker::Display
{
public:
    enum class Slot
    {
        capture,
        cabinet
    };

    explicit AmpEditor (const DeviceHandle&);
    ~AmpEditor() override;

    // What a file's row shows: its name, empty for none; and the lines under it (each empty for nothing to say), the first of
    // which says what to drop while there is none.
    juce::String getShownName (Slot) const;
    juce::String getDetails (Slot) const;
    juce::String getNote (Slot) const;

    // A row's buttons: the one that chooses a file, with the name of the one there is, and the one that takes it off, shown
    // while there is one.
    juce::Button& getChooseButton (Slot) const;
    juce::Button& getRemoveButton (Slot) const;

    // A file put on the amp as if dropped on it (returns whether the amp takes one of its kind: it is read in the background).
    bool dropFile (const juce::File&);

    // Whether a file held over the editor would go to a row, which is outlined then.
    bool isOutlined (Slot) const;

    // The Gate's bar: how loud what comes in is, in decibels, as it falls.
    juce::Component& getGateMeter() const noexcept;
    float getShownLevel() const noexcept;

    // Reads the amp's files again where they changed; the ticker does it.
    void refresh();

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    class FileRow;
    class GateMeter;

    FileRow* captureRow = nullptr;
    FileRow* cabinetRow = nullptr;
    GateMeter* gateMeter = nullptr;
    std::unique_ptr<juce::FileChooser> chooser;

    // What the rows were last filled from.
    bool everRead = false;
    std::shared_ptr<const devices::amp::Capture> shownCapture;
    std::uint32_t shownCabinet = 0; // the cabinet's number (Amp::getCabinetNumber())
    int shownLatency = 0;
    juce::String shownNames; // both files'

    FileRow& getRow (Slot) const;
    void outlineFor (const juce::File&);
    void outlineNothing();
    void chooseFile (Slot);
    void tick() override { refresh(); }
};
} // namespace phazite::ui
