// SPDX-License-Identifier: AGPL-3.0-or-later
// The Export window (docs/design.md, section 18; roadmap step 1.8): what it exports, the song or its stems (a file for
// each channel that reaches the master, step 2.11), the whole of it or a part (the loop or a section, as the song has it or as
// a loop that repeats without a gap, step S5.8), how they are written (WAV, FLAC or MP3, the sample rate, the bit depth
// or an MP3's bit rate, and for the song a loudness to normalize it to), where they go, how far the export is, and what it
// wrote. The choices are kept in the settings for the next export, all but the part, which is the song's own: the window
// opens with the whole of it. Or its notes, or a part's, as a MIDI file (step S5.8), which has no sound and so none of a sound
// file's choices; or, where there is a sharing server, the song as a share link (docs/design/sharing.md): exported into a file
// of its own, which is sent there, with what ShareForm.h has of it. Those two are a choice for each time, never kept. The songs
// shared show in this window too, in the place of all else until it goes back (SharedSongsPanel.h).
#pragma once

#include "ShareForm.h"
#include "SharedSongsPanel.h"
#include "player/project/Export.h"
#include "player/project/SharedSong.h"
#include "services/Settings.h"
#include "services/Sharing.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
class ExportPanel : public juce::Component,
                    private DisplayTicker::Display
{
public:
    // Starts an export of the open project's song, stems or notes with the settings to the file or folder; the export calls back
    // on the message thread when it is done, and deleting it first cancels it (player/project/Export.h).
    using StartExport = std::function<std::unique_ptr<SongExport> (const ExportSettings&, const juce::File&,
                                                                   std::function<void (const ExportReport&)> onFinished)>;

    // What a share link takes: the service, what the song and its version are called unless the user says otherwise, what a
    // link says of the song as it is when it is shared (all but its names and what its sound tells; its stems, which go along
    // only if the user says so), and the name of the command that opens the list of the songs shared, which its button here has
    // too; the links the song has, the one its last mix went to first, where its next goes unless the user says otherwise; and
    // what is told of the one it was shared on, and of the song as it is there. And what takes the version of the song that a
    // mix of a name is (services/SharedVersions.h), which calls back, at once or once it can, for the mix's sound to be made in
    // the same turn, or not at all; and whether the project would keep that version, which the form says then.
    struct Share
    {
        Sharing& sharing;
        juce::String title {}, version {};
        std::function<SharedSong()> describe {};
        juce::String listName {};
        SharedLinks links {};
        std::function<void (const SharedLink&, const SharedSong&)> onShared {};
        std::function<void (const juce::String& mix, std::function<void (bool go)> then)> takeVersion {};
        bool keepsVersion = false;
    };

    // defaultFile: where the song goes unless another file is chosen, with the chosen format's suffix; its stems go into
    // the folder next to it (getStemsFolder()). songSeconds: how long the song is, up to its end. stemNames: the channels
    // its stems are, in the mixer's order. Share: none where there is no sharing server, and no word of it then. And the parts
    // of the song there are to export in its place (player/project/internal/ExportScope.h: getSongParts()), each into a file,
    // or a folder of its stems, named after the song's and it unless the user names it. noteTracks: the tracks a MIDI file of the
    // whole song has the notes of, in the song's order.
    ExportPanel (Settings&, const juce::File& defaultFile, double songSeconds, const juce::StringArray& stemNames, StartExport,
                 std::optional<Share> = std::nullopt, std::vector<SongPart> = {}, const juce::StringArray& noteTracks = {});
    ~ExportPanel() override;

    // Asks whether to replace a file or folder that is there already, and calls back with the answer. An alert window,
    // unless replaced (tests).
    std::function<void (const juce::File&, std::function<void (bool replace)>)> askToReplace;

    // Close (or Cancel before an export), which also closes the dialog window it is in.
    std::function<void()> onClose;

    // While it exports, Escape asks whether to stop (an alert window, unless replaced: tests), and stops it only if told to,
    // saying so; Cancel stops it at once, as it says. Escape closes the window as any dialog's once nothing exports.
    std::function<void (std::function<void (bool stop)>)> askToStop;
    juce::String describeStopping() const; // what the question says of it

    // Its window closed while it exported (the close button, another project opening): the export stopped, which the window
    // that has gone can't say. What was under way: files being written, or the song on its way to a link of its own, or as the
    // next mix to one that is there.
    enum class Stopped
    {
        files,
        song,
        mix
    };

    std::function<void (Stopped)> onClosedWhileExporting;

    void parentHierarchyChanged() override; // listens for Escape in the window it is in

    ExportSettings getSettings() const; // as the controls show them
    bool isExportingStems() const;      // what the What box shows
    bool isExportingMidi() const;
    bool isSharing() const;
    const SongPart* getPart() const; // the one chosen; none for the whole song, and for a share link, which takes that
    juce::File getFile() const noexcept { return file; }
    juce::File getFolder() const noexcept { return folder; } // where the stems go
    juce::File getDestination() const { return isExportingStems() ? folder : file; }
    void setFile (const juce::File&);   // given the chosen format's suffix
    void setFolder (const juce::File&); // for the stems
    bool isExporting() const noexcept { return running != nullptr || sending != nullptr || ended.has_value(); }
    bool isShowingSongs() const { return songsList != nullptr && songsList->isVisible(); } // those shared

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;

    // For tests.
    juce::ComboBox& getWhatBox() noexcept { return whatBox; }
    juce::ComboBox& getPartBox() noexcept { return partBox; }
    juce::Button& getLoopBox() noexcept { return loopBox; }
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
    juce::Label& getStatusLabel() noexcept { return status; }
    juce::String getAbout() const { return about.getText(); }
    ShareForm* getShareForm() noexcept { return shareForm.get(); }
    SharedSongsPanel* getSongsList() noexcept { return songsList.get(); }
    double getProgress() const noexcept { return progress; }

private:
    Settings& settings;
    const StartExport startExport;
    const double songSeconds;
    const juce::StringArray stemNames, noteTracks;
    const juce::File songFile; // where the song goes, unless another file is chosen
    const std::vector<SongPart> parts;
    juce::StringArray fileNames; // without suffixes: the song's, then two for each part, as the song has it and as a loop
    juce::File file, folder;
    juce::File confirmedFile; // one to replace without asking: chosen in the file chooser, which asked, or exported here
    juce::File exportedTo;    // what the last export wrote, which Show shows
    bool exported = false;    // since the window opened
    std::unique_ptr<SongExport> running;
    const std::optional<Share> share;
    std::unique_ptr<Sharing::Sending> sending; // the song's sound on its way to the sharing server, once it is exported
    SharedSong sentSong;                       // what was said of it

    // What came of sharing the song while the window asked whether to stop that: it waits for the answer.
    struct Ended
    {
        juce::Result result;
        SharedLink link;
    };

    std::optional<Ended> ended;
    std::unique_ptr<juce::FileChooser> chooser;
    double progress = 0.0;   // what the progress bar shows
    double sampleRate = 0.0; // the one chosen, which the box shows but for an MP3 over MP3's highest: half of it then

    juce::Label heading, about, whatLabel, partLabel, formatLabel, sampleRateLabel, bitDepthLabel, bitRateLabel, loudnessLabel, targetLabel,
        ceilingLabel, hint, fileLabel, fileName, status;
    juce::ComboBox whatBox, partBox, formatBox, sampleRateBox, bitDepthBox, bitRateBox; // an MP3's bit rate where a bit depth is
    juce::ToggleButton loopBox;      // a tick box beside a part of the song: as a loop, or as the song has it
    juce::ToggleButton normalizeBox; // a tick box: the song's loudness normalized, or as it plays
    NumberField targetField, ceilingField;
    juce::TextButton changeFileButton, showButton, closeButton, exportButton;
    std::unique_ptr<ShareForm> shareForm;        // in the place of the format, the loudness and the file; none without a server
    juce::String saidOfLink;                     // of the link it shows, which holds no more once that goes
    juce::StringArray sentNotices;               // what its sound plays without (ExportReport::notices)
    std::unique_ptr<SharedSongsPanel> songsList; // the songs shared, as they were shown last; none before
    std::vector<juce::Component*> hidden;        // what the list shows in the place of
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
    void partChosen(); // as a loop if it is the loop, and into a file of its own
    int getFileNamePlace() const;
    void changeToItsFile(); // that of the part chosen, as the song has it or as a loop, and its folder of stems
    juce::String describePart (const SongPart&) const;
    bool isLooped() const;                          // a part chosen, and exported as a loop
    const SongPart::Extent* getExtent() const;      // the part's, as it is exported; none for the whole song
    const juce::StringArray& getStemNames() const;  // of what is exported
    const juce::StringArray& getNoteTracks() const; // the same
    ExportSettings::Format getFormat() const;       // a file's, for the song, its stems or its notes
    void updateTexts();                             // the heading, what it says about the song, the stems or the notes, and where they go
    void updateControls(); // which can be used, and the sample rates, and bit depths or bit rates, the format offers
    void chooseFile();
    void exportClicked();
    void start();
    void cancel();
    void letGo(); // of what is under way, of which nothing stays
    void finished (const ExportSettings&, const ExportReport&);
    std::optional<SharedSong> describeSong();             // as it is now; or none, which can't be shared, once that is said
    void startSharing();                                  // takes the song's version,
    void makeSound();                                     // exports its sound,
    void soundExported (SharedSong, const ExportReport&); // sends it,
    void shared (const juce::Result&, const SharedLink&); // and says how that went
    void showSongs();
    void goBackFromSongs();
    void setStatus (const juce::String&, juce::Colour Palette::*);
    void tick() override; // the progress, 10 times a second while it exports
};
} // namespace phazite::ui
