// SPDX-License-Identifier: AGPL-3.0-or-later
// The Export window (docs/design.md, section 18; roadmap step 1.8): what it exports, the song or its stems (a file for
// each channel that reaches the master, step 2.11), how they are written (WAV, FLAC or MP3, the sample rate, the bit depth
// or an MP3's bit rate, and for the song a loudness to normalize it to), where they go, how far the export is, and what it
// wrote. The choices are kept in the settings for the next export.
#pragma once

#include "player/project/Export.h"
#include "services/Settings.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
class ExportPanel : public juce::Component,
                    private DisplayTicker::Display
{
public:
    // Starts an export of the open project's song or stems with the settings to the file or folder; the export calls back
    // on the message thread when it is done, and deleting it first cancels it (player/project/Export.h).
    using StartExport = std::function<std::unique_ptr<SongExport> (const ExportSettings&, const juce::File&,
                                                                   std::function<void (const ExportReport&)> onFinished)>;

    // defaultFile: where the song goes unless another file is chosen, with the chosen format's suffix; its stems go into
    // the folder next to it (getStemsFolder()). songSeconds: how long the song is, up to its end. stemNames: the channels
    // its stems are, in the mixer's order.
    ExportPanel (Settings&, const juce::File& defaultFile, double songSeconds, const juce::StringArray& stemNames, StartExport);
    ~ExportPanel() override;

    // Asks whether to replace a file or folder that is there already, and calls back with the answer. An alert window,
    // unless replaced (tests).
    std::function<void (const juce::File&, std::function<void (bool replace)>)> askToReplace;

    // Close (or Cancel before an export), which also closes the dialog window it is in.
    std::function<void()> onClose;

    // While it exports, Escape asks whether to stop (an alert window, unless replaced: tests), and stops it only if told to,
    // saying so; Cancel stops it at once, as it says. Escape closes the window as any dialog's once nothing exports.
    std::function<void (std::function<void (bool stop)>)> askToStop;

    // Its window closed while it exported (the close button, another project opening): the export stopped, which the window
    // that has gone can't say.
    std::function<void()> onClosedWhileExporting;

    void parentHierarchyChanged() override; // listens for Escape in the window it is in

    ExportSettings getSettings() const; // as the controls show them
    bool isExportingStems() const;      // what the What box shows
    juce::File getFile() const noexcept { return file; }
    juce::File getFolder() const noexcept { return folder; } // where the stems go
    juce::File getDestination() const { return isExportingStems() ? folder : file; }
    void setFile (const juce::File&);   // given the chosen format's suffix
    void setFolder (const juce::File&); // for the stems
    bool isExporting() const noexcept { return running != nullptr; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;

    // For tests.
    juce::ComboBox& getWhatBox() noexcept { return whatBox; }
    juce::ComboBox& getFormatBox() noexcept { return formatBox; }
    juce::ComboBox& getSampleRateBox() noexcept { return sampleRateBox; }
    juce::ComboBox& getBitDepthBox() noexcept { return bitDepthBox; }
    juce::ComboBox& getBitRateBox() noexcept { return bitRateBox; }
    juce::Button& getNormalizeBox() noexcept { return normalizeBox; }
    NumberField& getTargetField() noexcept { return targetField; }
    NumberField& getCeilingField() noexcept { return ceilingField; }
    juce::TextButton& getExportButton() noexcept { return exportButton; }
    juce::TextButton& getCloseButton() noexcept { return closeButton; }
    juce::TextButton& getShowButton() noexcept { return showButton; }
    juce::String getStatus() const { return status.getText(); }
    juce::String getAbout() const { return about.getText(); }

private:
    Settings& settings;
    const StartExport startExport;
    const double songSeconds;
    const juce::StringArray stemNames;
    juce::File file, folder;
    juce::File confirmedFile; // one to replace without asking: chosen in the file chooser, which asked, or exported here
    juce::File exportedTo;    // what the last export wrote, which Show shows
    bool exported = false;    // since the window opened
    std::unique_ptr<SongExport> running;
    std::unique_ptr<juce::FileChooser> chooser;
    double progress = 0.0;   // what the progress bar shows
    double sampleRate = 0.0; // the one chosen, which the box shows but for an MP3 over MP3's highest: half of it then

    juce::Label heading, about, whatLabel, formatLabel, sampleRateLabel, bitDepthLabel, bitRateLabel, loudnessLabel, targetLabel,
        ceilingLabel, hint, fileLabel, fileName, status;
    juce::ComboBox whatBox, formatBox, sampleRateBox, bitDepthBox, bitRateBox; // an MP3's bit rate where a bit depth is
    juce::ToggleButton normalizeBox;                                           // a tick box: the song's loudness normalized, or as it plays
    NumberField targetField, ceilingField;
    juce::TextButton changeFileButton, showButton, closeButton, exportButton;
    juce::ProgressBar progressBar { progress };
    juce::String shownWait; // what the bar says of a plug-in the export waits for (ProgressPanel::showWait())

    // Escape in its window, which the window would close on.
    struct EscapeKeys : public juce::KeyListener
    {
        explicit EscapeKeys (ExportPanel& p)
            : panel (p)
        {
        }
        bool keyPressed (const juce::KeyPress&, juce::Component*) override;
        ExportPanel& panel;
    };

    EscapeKeys escapeKeys { *this };
    juce::Component::SafePointer<juce::Component> keysWindow; // the window it listens to
    bool asking = false;                                      // whether to stop, after Escape
    bool escapePressed (const juce::KeyPress&);               // true if it took the key

    void readSettings();
    void writeSettings();
    void updateTexts();    // the heading, what it says about the song or the stems, and where they go
    void updateControls(); // which can be used, and the sample rates, and bit depths or bit rates, the format offers
    void chooseFile();
    void exportClicked();
    void start();
    void cancel();
    void finished (const ExportSettings&, const ExportReport&);
    void tick() override; // the progress, 10 times a second while it exports
};
} // namespace phazite::ui
