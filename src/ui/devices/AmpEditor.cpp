// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AmpEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "devices/amp/Amp.h"
#include "devices/amp/Capture.h"
#include "model/base/RealPath.h"
#include "model/devices/Sfz.h"
#include "model/engine/AudioFiles.h"
#include "player/devices/PlayedDevice.h"
#include "ui/components/ValueText.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <memory>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using devices::Amp;

    constexpr int rowWidth = 360, narrowestRow = 150;       // a file's row, wide enough for some 45 letters, and the narrowest
    constexpr int meterHeight = 18, meterLeast = 10;        // the Gate's bar
    constexpr float lowestLevel = -90.0f, levelFall = 1.5f; // its scale's bottom, and how far it falls a tick, in decibels
    constexpr float heldOpen = 0.5f;                        // how far open the gate is as it is lit

    // A text from a capture's file as the window may show it: without controls, bidirectional or invisible characters.
    juce::String showable (const juce::String& text)
    {
        const auto shown = sfz::makeShowable (text.toStdString());
        return juce::String::fromUTF8 (shown.data(), (int) shown.size());
    }

    // What a capture's file says of it: its own name where that isn't the file's, the gear, who made it and its tone.
    juce::String describeDetails (const devices::amp::CaptureDetails& details, const juce::String& fileName)
    {
        juce::StringArray parts;

        for (const auto& each : { details.name, details.gear })
            if (const auto shown = showable (each); shown.isNotEmpty() && shown != fileName)
                parts.addIfNotAlreadyThere (shown);

        if (const auto author = showable (details.author); author.isNotEmpty())
            parts.add (words::ampEditor::readouts::author (author));

        if (const auto tone = showable (details.tone); tone.isNotEmpty())
            parts.add (words::ampEditor::readouts::tone (tone));

        return parts.joinIntoString ("  ");
    }
} // namespace

//==============================================================================
// A file the amp plays through: its name on the button that chooses another, as the Sampler's sound's is, and the button that
// takes it off beside it, over its lines.
class AmpEditor::FileRow : public juce::Component
{
public:
    FileRow (int numberOfLines, const juce::String& rowTitle, const juce::String& toDrop, const juce::String& chooseTitle,
             const juce::String& chooseTip, const juce::String& removeTitle, const juce::String& removeTip)
        : lines (numberOfLines),
          dropText (toDrop),
          details (toDrop),
          remove (removeTitle, Icon::close)
    {
        setTitle (rowTitle);
        setDescription (toDrop);
        setButtonIntent (choose, ButtonIntent::open);
        choose.setButtonText (words::ampEditor::buttons::choose);
        choose.setTitle (chooseTitle);
        choose.setTooltip (chooseTip);
        addAndMakeVisible (choose);
        setButtonIntent (remove, ButtonIntent::act);
        remove.setTooltip (removeTip);
        remove.setQuiet (true);
        addChildComponent (remove);
    }

    juce::TextButton& getChoose() noexcept { return choose; }
    IconButton& getRemove() noexcept { return remove; }
    const juce::String& getShownName() const noexcept { return name; }
    const juce::String& getDetails() const noexcept { return details; }
    const juce::String& getNote() const noexcept { return note; }
    bool isOutlined() const noexcept { return outlined; }

    int getRowHeight() const noexcept { return controlHeight + lines * labelLineHeight; }

    // What it holds: a file's name and what its lines say; or an empty name for none, and the line under the button says what
    // to drop.
    void show (const juce::String& fileName, const juce::String& fileDetails, const juce::String& shownNote)
    {
        const auto hasFile = fileName.isNotEmpty();
        const auto shownDetails = hasFile ? fileDetails : dropText;

        if (fileName == name && shownDetails == details && shownNote == note)
            return;

        name = fileName;
        details = shownDetails;
        note = shownNote;
        choose.setButtonText (hasFile ? name : juce::String (words::ampEditor::buttons::choose));
        remove.setVisible (hasFile);
        juce::StringArray said { name, details, note };
        said.removeEmptyStrings();
        setDescription (said.joinIntoString ("\n"));
        resized();
        repaint();
    }

    void setOutlined (bool now)
    {
        if (std::exchange (outlined, now) != now)
            repaint();
    }

    void resized() override
    {
        // The button as wide as its name asks for and the row has room for, the other right after it.
        auto row = getLocalBounds().removeFromTop (std::min (getHeight(), controlHeight));
        const auto room = std::max (0, row.getWidth() - (remove.isVisible() ? row.getHeight() + Space::xs : 0));
        choose.setBounds (
            row.removeFromLeft (std::min (room, std::max (soundNameLeastWidth, choose.getBestWidthForHeight (controlHeight)))));
        row.removeFromLeft (Space::xs);
        remove.setBounds (row.removeFromLeft (row.getHeight()));
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        auto under = getLocalBounds().withTrimmedTop (controlHeight);
        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));

        for (const auto* line : { &details, &note })
        {
            if (line->isEmpty())
                continue;

            g.drawText (*line, under.removeFromTop (labelLineHeight), juce::Justification::centredLeft, true);
        }

        if (outlined)
        {
            g.setColour (p.accent);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), getShapeCorner (*this, cornerRadius), 2.0f);
        }
    }

private:
    const int lines;
    const juce::String dropText;
    juce::String name, details, note;
    juce::TextButton choose;
    IconButton remove;
    bool outlined = false;
};

//==============================================================================
// How loud what comes in is, against the Gate's Threshold.
class AmpEditor::GateMeter : public juce::Component,
                             private DisplayTicker::Display
{
public:
    explicit GateMeter (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          gate (getParameterOf (device, Amp::gate)),
          threshold (getParameterOf (device, Amp::gateThreshold))
    {
        setTitle (words::ampEditor::titles::inputLevel);
        setHelpText (words::ampEditor::texts::howLoudTheGuitar);
        setInterceptsMouseClicks (false, false);
    }

    float getLevel() const noexcept { return level; }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto area =
            getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth(), (float) std::min (getHeight(), meterHeight));
        graph::paintBackground (g, p, getLook (*this), area);
        const auto inner = area.reduced ((float) Space::xs);
        const auto xFor = [inner] (float decibels)
        { return inner.getX() + inner.getWidth() * juce::jlimit (0.0f, 1.0f, 1.0f - decibels / lowestLevel); };

        const auto tint = getDeviceTint (*this);
        g.setColour (isOpen ? tint : tint.withAlpha (GraphTint::partOff));
        g.fillRect (inner.withRight (xFor (level)));

        // The Threshold, while the gate is on.
        if (isOn)
        {
            const auto x = xFor (shownThreshold);
            g.setColour (p.text);
            g.fillRect (juce::Rectangle<float> (GraphTint::curveWidth, area.getHeight()).withCentre ({ x, area.getCentreY() }));
        }
    }

private:
    DeviceHandle device;
    ParameterHandle gate, threshold;
    DrawnNumbers drawn;
    float level = lowestLevel, shownThreshold = 0.0f;
    bool isOn = false, isOpen = true;

    // Shown again: how loud it is now, not the loudest while nobody looked.
    void shownAgain() override
    {
        if (auto* amp = findProcessor<Amp> (device))
            amp->takeInputPeak();

        level = lowestLevel;
    }

    void tick() override
    {
        auto peak = 0.0f;
        isOn = gate.getValue() >= 0.5f;
        isOpen = true;
        shownThreshold = threshold.getValue();

        if (auto* amp = findProcessor<Amp> (device))
        {
            peak = amp->takeInputPeak();
            isOpen = amp->getGateOpening() >= heldOpen;
        }

        level = std::max ({ lowestLevel, juce::Decibels::gainToDecibels (peak, lowestLevel), level - levelFall });

        if (drawn.changed ({ level, isOn ? 1.0f : 0.0f, isOpen ? 1.0f : 0.0f, shownThreshold }))
            repaint();
    }
};

//==============================================================================
AmpEditor::AmpEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    namespace said = words::ampEditor;

    auto& capture =
        keep (std::make_unique<FileRow> (2, said::titles::capture, said::texts::dropACapture, said::titles::chooseCapture,
                                         said::tooltips::choosesACapture, said::titles::removeCapture, said::tooltips::takesTheCaptureOff));
    auto& cabinet =
        keep (std::make_unique<FileRow> (1, said::titles::cabinet, said::texts::dropACabinet, said::titles::chooseCabinet,
                                         said::tooltips::choosesACabinet, said::titles::removeCabinet, said::tooltips::takesTheCabinetOff));
    captureRow = &capture;
    cabinetRow = &cabinet;
    capture.getChoose().onClick = [this] { chooseFile (Slot::capture); };
    cabinet.getChoose().onClick = [this] { chooseFile (Slot::cabinet); };
    capture.getRemove().onClick = [this]
    {
        device.removeCapture();
        refresh();
    };
    cabinet.getRemove().onClick = [this]
    {
        device.removeCabinet();
        refresh();
    };

    // The files' rows, which narrow first, as a picture does elsewhere: their names and lines are cut where they don't fit.
    const auto makeRowPart = [] (const juce::String& title, FileRow& row)
    {
        return DeviceLayout::Part { .title = title,
                                    .name = {},
                                    .content = &row,
                                    .width = rowWidth,
                                    .height = row.getRowHeight(),
                                    .minimumHeight = row.getRowHeight(),
                                    .grows = false,
                                    .minimumWidth = narrowestRow };
    };

    const auto capturePart = makeRowPart (said::titles::capture, capture);
    auto cabinetPart = makeRowPart (said::titles::cabinet, cabinet);
    cabinetPart.titleSwitch = &makePartSwitch (Amp::cabinet, cabinet);

    // The Gain and the Gate, before them; the Tone after, and the Output, last: the Trim where it shows alone.
    const auto gainPart = makeControlsPart ({}, { Amp::inputGain }, 1, ParameterControls::Size::large).withName (said::parts::drive);
    auto& meter = keep (std::make_unique<GateMeter> (device));
    gateMeter = &meter;
    auto gatePart = makePicturePart (said::parts::gate, meter, meterHeight, meterLeast, { Amp::gateThreshold, Amp::gateRelease }, 2);
    gatePart.grows = false; // a bar, as thick and as long at any size, its knobs right under it
    gatePart.takesWidth = false;
    gatePart.titleSwitch = &makePartSwitch (Amp::gate, *gatePart.content);
    const auto tonePart = makeControlsPart (said::parts::tone, { Amp::bass, Amp::middle, Amp::treble }, 3);
    auto outputPart = makeControlsPart ({}, { Amp::outputGain }, 1).withName (said::parts::trim);
    outputPart.standsAtEnd = true;

    setParts ({ { gainPart, gatePart }, { capturePart, cabinetPart }, { tonePart, outputPart } });
    nameColumnOf (*gainPart.content, said::parts::input);
    nameColumnOf (capture, said::parts::files);
    refresh();
}

AmpEditor::~AmpEditor() = default;

AmpEditor::FileRow& AmpEditor::getRow (Slot slot) const
{
    return slot == Slot::capture ? *captureRow : *cabinetRow;
}

juce::String AmpEditor::getShownName (Slot slot) const
{
    return getRow (slot).getShownName();
}

juce::String AmpEditor::getDetails (Slot slot) const
{
    return getRow (slot).getDetails();
}

juce::String AmpEditor::getNote (Slot slot) const
{
    return getRow (slot).getNote();
}

juce::Button& AmpEditor::getChooseButton (Slot slot) const
{
    return getRow (slot).getChoose();
}

juce::Button& AmpEditor::getRemoveButton (Slot slot) const
{
    return getRow (slot).getRemove();
}

bool AmpEditor::isOutlined (Slot slot) const
{
    return getRow (slot).isOutlined();
}

juce::Component& AmpEditor::getGateMeter() const noexcept
{
    return *gateMeter;
}

float AmpEditor::getShownLevel() const noexcept
{
    return gateMeter->getLevel();
}

void AmpEditor::refresh()
{
    namespace said = words::ampEditor;

    // What the amp plays, asked for again only when it is given another: its capture by itself, and its cabinet by its number,
    // each read without a lock; and the names of the files, which alone change where one that can't be read is put on, taken
    // off or put back by Undo, or where nothing plays the song: the files aren't looked for at each tick. An amp made anew
    // for another capture's latency (SongPlayer.h) counts from the start, but comes with another capture.
    auto* amp = findProcessor<Amp> (device);
    std::shared_ptr<const devices::amp::Capture> capture;
    auto cabinetNumber = shownCabinet;
    auto latency = 0;
    const auto names = device.getCaptureName() + "\n" + device.getCabinetName();

    if (amp != nullptr)
    {
        capture = amp->getCapture();
        cabinetNumber = amp->getCabinetNumber();
        latency = amp->getLatencySamples();
    }
    else
    {
        capture = shownCapture;
    }

    if (everRead && capture == shownCapture && cabinetNumber == shownCabinet && latency == shownLatency && names == shownNames)
        return;

    if (amp == nullptr)
        capture = device.getCapture();

    everRead = true;
    shownCapture = capture;
    shownCabinet = cabinetNumber;
    shownLatency = latency;
    shownNames = names;

    // The capture: what its file says, and its rate, with how far behind that puts it.
    const auto captureName = showable (device.getCaptureName());
    juce::String details, note;

    if (capture != nullptr && captureName.isNotEmpty())
    {
        details = describeDetails (capture->getDetails(), captureName);
        const auto rate = formatSampleRate (capture->getDetails().sampleRate);
        const auto* scope = findScope (device);
        const auto engineRate = scope != nullptr ? scope->getSampleRate() : 0.0;
        note = latency > 0 && engineRate > 0.0
                   ? juce::String (said::readouts::rateBehind (rate, units::milliseconds (juce::String (1000.0 * latency / engineRate, 1))))
                   : juce::String (said::readouts::rate (rate));
    }
    else if (captureName.isNotEmpty())
    {
        details = said::readouts::captureUnread;
    }

    captureRow->show (captureName, details, note);

    // The cabinet: its response's length.
    const auto cabinetName = showable (device.getCabinetName());
    const auto response = amp != nullptr ? amp->getCabinet() : nullptr;
    juce::String length;

    if (response != nullptr && cabinetName.isNotEmpty())
    {
        const auto seconds = response->audio.getNumSamples() / std::max (1.0, response->sampleRate);
        length = seconds > Amp::cabinetSeconds
                     ? juce::String (said::readouts::longResponse (units::seconds (juce::String (Amp::cabinetSeconds, 1))))
                     : juce::String (said::readouts::response (units::milliseconds (juce::roundToInt (seconds * 1000.0))));
    }
    else if (amp != nullptr && cabinetName.isNotEmpty())
        length = said::readouts::cabinetUnread;

    cabinetRow->show (cabinetName, length, {});
}

bool AmpEditor::dropFile (const juce::File& file)
{
    return device.setAmpFile (file);
}

void AmpEditor::chooseFile (Slot slot)
{
    namespace said = words::ampEditor;
    const auto forCapture = slot == Slot::capture;

    // not user text in the block below: the chooser's pattern of file names, which no one reads as words
    const auto pattern = forCapture ? juce::String ("*.nam") : getSoundFilePattern();

    chooser = std::make_unique<juce::FileChooser> (
        forCapture ? juce::String (said::texts::captureChooser) : juce::String (said::texts::cabinetChooser), juce::File(), pattern);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<AmpEditor> (this)] (const juce::FileChooser& chosen)
                          {
                              if (safe != nullptr && chosen.getResult() != juce::File())
                                  safe->dropFile (getRealPath (chosen.getResult()));
                          });
}

//==============================================================================
void AmpEditor::outlineFor (const juce::File& file)
{
    const auto isCapture = DeviceHandle::isCaptureFile (file);
    captureRow->setOutlined (isCapture);
    cabinetRow->setOutlined (! isCapture);
}

void AmpEditor::outlineNothing()
{
    captureRow->setOutlined (false);
    cabinetRow->setOutlined (false);
}

bool AmpEditor::isInterestedInDragSource (const SourceDetails& details)
{
    const auto file = getDraggedFile (details.description);
    return file.has_value() && device.canTakeAmpFile (*file);
}

void AmpEditor::itemDragEnter (const SourceDetails& details)
{
    if (const auto file = getDraggedFile (details.description))
        outlineFor (*file);
}

void AmpEditor::itemDragExit (const SourceDetails&)
{
    outlineNothing();
}

void AmpEditor::itemDropped (const SourceDetails& details)
{
    outlineNothing();

    if (const auto file = getDraggedFile (details.description); file.has_value() && dropFile (*file))
        markPlaced (details.description);
}

bool AmpEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1 && device.canTakeAmpFile (juce::File (files[0]));
}

void AmpEditor::fileDragEnter (const juce::StringArray& files, int, int)
{
    if (files.size() == 1)
        outlineFor (juce::File (files[0]));
}

void AmpEditor::fileDragExit (const juce::StringArray&)
{
    outlineNothing();
}

void AmpEditor::filesDropped (const juce::StringArray& files, int, int)
{
    outlineNothing();

    if (files.size() == 1)
        dropFile (getRealPath (juce::File (files[0])));
}
} // namespace phazite::ui
