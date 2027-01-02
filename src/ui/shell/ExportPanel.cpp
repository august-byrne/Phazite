// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ExportPanel.h"
#include "ProgressPanel.h"
#include "model/base/RealPath.h"
#include "ui/components/DayText.h"
#include "ui/components/ValueText.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <cmath>
#include <cstddef>
#include <iterator>
#include <utility>

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;

namespace
{
    constexpr int labelWidth = 112;
    constexpr int boxWidth = 176;
    constexpr int fieldWidth = 112;
    constexpr int secondLabelWidth = labelWidth / 2 + Space::l; // of a row's second field
    constexpr int buttonWidth = 96;
    constexpr int aboutHeight = 72; // four lines
    constexpr int hintHeight = 56;

    // A menu item's ID is its place in its list, from 1, but for what is exported, where MIDI is listed before the share link.
    constexpr int songID = 1, stemsID = 2, linkID = 3, midiID = 4;
    constexpr int numSampleRates = (int) std::size (exportSampleRates);
    constexpr int numBitDepths = (int) std::size (exportBitDepths);
    constexpr int numBitRates = (int) std::size (exportBitRates);

    // The formats, in the order they are listed: each with the word the settings keep it by (Settings::exportFormat).
    struct FormatChoice
    {
        ExportSettings::Format format;
        const char* word;
        text::Text name;
    };

    constexpr FormatChoice formats[] { { ExportSettings::Format::wav, "wav", words::exportPanel::menu::wav },
                                       { ExportSettings::Format::flac, "flac", words::exportPanel::menu::flacLosslessSmaller },
                                       { ExportSettings::Format::mp3, "mp3", words::exportPanel::menu::mp3SmallForSharing } };
    constexpr int numFormats = (int) std::size (formats);

    constexpr bool areFormatWordsTaken()
    {
        for (const auto& choice : formats)
            if (! Settings::exportFormat.allows (choice.word))
                return false;

        return true;
    }

    static_assert (areFormatWordsTaken(), "each format's word is one Settings::exportFormat takes");

    // The ID of the format kept by a word; the first's, for a word that is none's.
    int findFormatID (const juce::String& word)
    {
        for (int i = 0; i < numFormats; ++i)
            if (word == formats[i].word)
                return i + 1;

        return 1;
    }

    // What an item of a list of choices stands for, by its ID.
    template <typename Value, std::size_t count>
    const Value& getChoice (const Value (&values)[count], const juce::ComboBox& box)
    {
        return values[juce::jlimit (0, (int) count - 1, box.getSelectedId() - 1)];
    }

    juce::String getBitDepthName (int bits)
    {
        namespace said = words::exportPanel::bitDepths;

        if (bits == 16)
            return said::dithered;

        return bits == 32 ? said::floating (bits) : said::whole (bits);
    }

    juce::String getBitRateName (int bitRate)
    {
        namespace said = words::exportPanel::bitRates;

        if (bitRate == exportBitRates[numBitRates - 1])
            return said::best (bitRate);

        return bitRate == exportBitRates[0] ? said::smallest (bitRate) : said::plain (bitRate);
    }

    // What is said of an export done, with what it was made without, each on a line of its own.
    juce::String withNotices (const juce::String& said, const juce::StringArray& notices)
    {
        return said + (notices.isEmpty() ? juce::String() : "\n" + notices.joinIntoString ("\n"));
    }

    // The colour that is in: one that stands out where the song plays without something.
    juce::Colour Palette::* getColourOf (const juce::StringArray& notices)
    {
        return notices.isEmpty() ? &Palette::text : &Palette::warning;
    }

    // The ID of the item whose value is closest to the one given.
    template <typename Value, std::size_t count>
    int findID (const Value (&values)[count], double value)
    {
        int best = 0;

        for (int i = 1; i < (int) count; ++i)
            if (std::abs ((double) values[i] - value) < std::abs ((double) values[best] - value))
                best = i;

        return best + 1;
    }
} // namespace

ExportPanel::ExportPanel (Settings& s, const juce::File& defaultFile, double seconds, const juce::StringArray& stems, StartExport start,
                          std::optional<Share> toShare, std::vector<SongPart> songParts, const juce::StringArray& tracksWithNotes)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 10.0),
      settings (s),
      startExport (std::move (start)),
      songSeconds (seconds),
      stemNames (stems),
      noteTracks (tracksWithNotes),
      songFile (defaultFile),
      parts (std::move (songParts)),
      share (std::move (toShare)),
      targetField (words::exportPanel::texts::loudnessTarget, minLoudnessTarget, maxLoudnessTarget, 0.5,
                   Settings::exportLoudnessTarget.defaultValue),
      ceilingField (words::exportPanel::texts::truePeakCeiling, minTruePeakCeiling, maxTruePeakCeiling, 0.1,
                    Settings::exportTruePeakCeiling.defaultValue),
      changeFileButton (words::exportPanel::controls::change),
      closeButton (buttons::cancel),
      exportButton (words::exportPanel::controls::exportFile)
{
    setTitle (words::exportPanel::titles::exportText);
    heading.setFont (juce::FontOptions (TextSize::heading, juce::Font::bold));

    const std::pair<juce::Label*, text::Text> labelTexts[] {
        { &whatLabel, words::exportPanel::texts::exportText },   { &partLabel, words::exportPanel::texts::part },
        { &formatLabel, words::exportPanel::texts::format },     { &sampleRateLabel, words::exportPanel::texts::sampleRate },
        { &bitDepthLabel, words::exportPanel::texts::bitDepth }, { &bitRateLabel, words::exportPanel::texts::bitRate },
        { &loudnessLabel, words::exportPanel::texts::loudness }, { &targetLabel, words::exportPanel::texts::target },
        { &ceilingLabel, words::exportPanel::texts::ceiling }
    };

    for (const auto& [label, text] : labelTexts)
        label->setText (text, juce::dontSendNotification);

    for (auto* label : { &about, &hint, &status })
        label->setJustificationType (juce::Justification::topLeft);

    status.setMinimumHorizontalScale (1.0f); // onto another line rather than squeezed

    whatBox.setTitle (words::exportPanel::titles::exportText);
    whatBox.addItem (words::exportPanel::menu::theSong, songID);
    whatBox.addItem (words::exportPanel::menu::stemsAFileFor, stemsID);
    whatBox.addItem (words::exportPanel::menu::midiTheNotesOf, midiID);

    if (share.has_value())
        whatBox.addItem (words::exportPanel::menu::shareLink, linkID);

    whatBox.onChange = [this]
    {
        changeToItsFile(); // a MIDI file's suffix, or the format's again; and a part's notes are never a loop
        updateControls();
    };

    // The whole song, or a part of it: the first item, and each part in its order.
    partBox.setTitle (words::exportPanel::titles::part);
    partBox.addItem (words::exportPanel::menu::theWholeSong, 1);
    fileNames.add (songFile.getFileNameWithoutExtension());

    for (const auto& part : parts)
    {
        partBox.addItem (describePart (part), partBox.getNumItems() + 1);

        for (const auto& name : { part.fileName, part.loopFileName })
            fileNames.add (getPartFile (songFile, name).getFileNameWithoutExtension());
    }

    partBox.setSelectedId (1, juce::dontSendNotification);
    partBox.setTooltip (parts.empty() ? words::exportPanel::tooltips::partsThereCanBe : words::exportPanel::tooltips::allOrPart);
    partBox.onChange = [this] { partChosen(); };

    loopBox.setButtonText (words::exportPanel::menu::asLoop);
    loopBox.setTitle (words::exportPanel::titles::asLoop);
    loopBox.setTooltip (words::exportPanel::tooltips::repeatsWithoutGap);
    setButtonIntent (loopBox, ButtonIntent::toggle);
    loopBox.onClick = [this]
    {
        confirmedFile = juce::File();
        changeToItsFile();
        updateControls();
    };

    formatBox.setTitle (words::exportPanel::titles::format);

    for (int i = 0; i < numFormats; ++i)
        formatBox.addItem (formats[i].name, i + 1);

    formatBox.onChange = [this]
    {
        updateControls();
        setFile (file);
    };

    sampleRateBox.setTitle (words::exportPanel::titles::sampleRate);

    for (int i = 0; i < numSampleRates; ++i)
        sampleRateBox.addItem (formatSampleRate (exportSampleRates[i]), i + 1);

    sampleRateBox.onChange = [this] { sampleRate = getChoice (exportSampleRates, sampleRateBox); };

    bitDepthBox.setTitle (words::exportPanel::titles::bitDepth);

    for (int i = 0; i < numBitDepths; ++i)
        bitDepthBox.addItem (getBitDepthName (exportBitDepths[i]), i + 1);

    bitRateBox.setTitle (words::exportPanel::titles::bitRate);

    for (int i = 0; i < numBitRates; ++i)
        bitRateBox.addItem (getBitRateName (exportBitRates[i]), i + 1);

    // A tick box, Normalize: two options, one of them as it plays.
    normalizeBox.setButtonText (words::exportPanel::menu::normalize);
    normalizeBox.setTitle (words::exportPanel::titles::loudness);
    setButtonIntent (normalizeBox, ButtonIntent::toggle);
    normalizeBox.onClick = [this] { updateControls(); };

    showAsLoudness (targetField);
    targetField.setTooltip (words::exportPanel::tooltips::theSongsIntegratedLoudness);
    showAsTruePeak (ceilingField);
    ceilingField.setTooltip (words::exportPanel::tooltips::normalizingNeverTakes);

    fileName.setTitle (words::exportPanel::titles::file);
    setButtonIntent (changeFileButton, ButtonIntent::open);
    changeFileButton.setTooltip (words::exportPanel::tooltips::choosesAnotherFileOr);
    changeFileButton.onClick = [this] { chooseFile(); };
    setButtonIntent (showButton, ButtonIntent::open);
    showButton.setButtonText (getShowInFolderText());
    showButton.setTooltip (words::exportPanel::tooltips::showsWhatWasExported);
    showButton.onClick = [this] { exportedTo.revealToUser(); };
    setButtonIntent (closeButton, ButtonIntent::act);
    closeButton.onClick = [this]
    {
        if (isExporting())
        {
            cancel();
            return;
        }

        if (onClose != nullptr)
            onClose();

        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0); // which deletes it
    };
    setButtonIntent (exportButton, ButtonIntent::act);
    exportButton.onClick = [this] { exportClicked(); };
    progressBar.setTitle (words::exportPanel::titles::exportProgress);

    askToReplace = [this] (const juce::File& existing, std::function<void (bool)> callback)
    {
        namespace said = words::exportPanel::replace;
        const auto where = existing.getParentDirectory().getFullPathName();
        juce::AlertWindow::showAsync (
            juce::MessageBoxOptions()
                .withIconType (juce::MessageBoxIconType::QuestionIcon)
                .withTitle (said::title (existing.getFileName()))
                .withMessage (existing.isDirectory() ? juce::String (said::folder (where)) : juce::String (said::file (where)))
                .withButton (words::exportPanel::texts::replace, 1)
                .withButton (buttons::cancel, 0)
                .withAssociatedComponent (this),
            [answer = std::move (callback)] (int result) { answer (result == 1); });
    };

    askToStop = [this] (std::function<void (bool)> callback)
    {
        namespace asks = words::exportPanel::texts;
        namespace shareAsks = words::exportPanel::share;
        const auto sharing = isSharing();
        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                          .withTitle (sharing ? shareAsks::stopTitle : asks::stopTheExport)
                                          .withMessage (describeStopping())
                                          .withButton (sharing ? shareAsks::stopSharing : asks::stopExporting, 1)
                                          .withButton (sharing ? shareAsks::keepSharing : asks::keepExporting, 0)
                                          .withAssociatedComponent (this),
                                      [answer = std::move (callback)] (int result) { answer (result == 1); });
    };

    for (auto* c : std::initializer_list<juce::Component*> {
             &heading,          &about,           &whatLabel,     &whatBox,       &partLabel,    &partBox,      &loopBox,    &formatLabel,
             &formatBox,        &sampleRateLabel, &sampleRateBox, &bitDepthLabel, &bitDepthBox,  &bitRateLabel, &bitRateBox, &loudnessLabel,
             &normalizeBox,     &targetLabel,     &targetField,   &ceilingLabel,  &ceilingField, &hint,         &fileLabel,  &fileName,
             &changeFileButton, &progressBar,     &status,        &showButton,    &closeButton,  &exportButton })
        addAndMakeVisible (c);

    if (share.has_value())
    {
        shareForm =
            std::make_unique<ShareForm> (share->sharing, share->title, share->version, share->links, share->listName, share->keepsVersion);
        shareForm->onChange = [this]
        {
            updateTexts();
            updateControls();
        };
        shareForm->onLinkGone = [this]
        {
            if (status.getText() == saidOfLink)
                setStatus ({}, &Palette::textMuted);
        };
        shareForm->onShowSharedSongs = [this] { showSongs(); };
        const auto song = share->describe();
        shareForm->setStems ((int) song.stems.size(), findWhyNoStems (song));
        addChildComponent (*shareForm);
    }

    showButton.setVisible (false); // once there is a file
    readSettings();
    setFile (songFile);
    setFolder (getStemsFolder (songFile));
    updateTexts();
    updateControls();
    lookAndFeelChanged();
}

ExportPanel::~ExportPanel()
{
    if (keysWindow != nullptr)
        keysWindow->removeKeyListener (&escapeKeys);

    // Its window closed with an export still going (the window's close button, another project opening): it stops, and says
    // so where the window was.
    const auto wasExporting = isExporting();
    const auto stopped = ! isSharing() ? Stopped::files : shareForm->getChosenLink().isEmpty() ? Stopped::song : Stopped::mix;
    letGo();

    if (wasExporting && onClosedWhileExporting != nullptr)
        onClosedWhileExporting (stopped);
}

void ExportPanel::parentHierarchyChanged()
{
    // Escape reaches the dialog window's key listeners before the window, which closes on it.
    if (auto* window = getTopLevelComponent(); window != keysWindow.getComponent())
    {
        if (keysWindow != nullptr)
            keysWindow->removeKeyListener (&escapeKeys);

        keysWindow = window != this ? window : nullptr;

        if (keysWindow != nullptr)
            keysWindow->addKeyListener (&escapeKeys);
    }
}

bool ExportPanel::EscapeKeys::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    return panel.escapePressed (key);
}

bool ExportPanel::escapePressed (const juce::KeyPress& key)
{
    // From the songs shared Escape goes back. While it exports, it doesn't close the window and throw the export away: it asks
    // first, as Cancel's tooltip says what Cancel does. Otherwise it closes the window, as in any dialog.
    if (key == juce::KeyPress::escapeKey && isShowingSongs())
    {
        goBackFromSongs();
        return true;
    }

    if (key != juce::KeyPress::escapeKey || ! isExporting())
        return false;

    if (! asking && askToStop != nullptr)
    {
        asking = true;
        askToStop (
            [safeThis = juce::Component::SafePointer<ExportPanel> (this)] (bool stop)
            {
                if (safeThis == nullptr)
                    return;

                safeThis->asking = false;

                if (stop && safeThis->isExporting())
                    safeThis->cancel();
                else if (const auto held = std::exchange (safeThis->ended, std::nullopt); held.has_value())
                    safeThis->shared (held->result, held->link);
            });
    }

    return true;
}

juce::String ExportPanel::describeStopping() const
{
    return isSharing() ? shareForm->describeStopping() : juce::String (words::exportPanel::texts::whatItHasWritten);
}

bool ExportPanel::isExportingStems() const
{
    return whatBox.getSelectedId() == stemsID;
}

bool ExportPanel::isExportingMidi() const
{
    return whatBox.getSelectedId() == midiID;
}

bool ExportPanel::isSharing() const
{
    return whatBox.getSelectedId() == linkID;
}

const SongPart* ExportPanel::getPart() const
{
    const auto index = partBox.getSelectedId() - 2; // after the whole song
    return ! isSharing() && juce::isPositiveAndBelow (index, (int) parts.size()) ? &parts[(size_t) index] : nullptr;
}

bool ExportPanel::isLooped() const
{
    return getPart() != nullptr && ! isExportingMidi() && loopBox.getToggleState(); // notes have nothing that rings on
}

const SongPart::Extent* ExportPanel::getExtent() const
{
    const auto* part = getPart();
    return part == nullptr ? nullptr : isLooped() ? &part->asLoop : &part->inSong;
}

const juce::StringArray& ExportPanel::getStemNames() const
{
    const auto* extent = getExtent();
    return extent != nullptr ? extent->stems : stemNames;
}

const juce::StringArray& ExportPanel::getNoteTracks() const
{
    const auto* extent = getExtent();
    return extent != nullptr ? extent->notes : noteTracks;
}

ExportSettings::Format ExportPanel::getFormat() const
{
    return isExportingMidi() ? ExportSettings::Format::midi : getChoice (formats, formatBox).format;
}

juce::String ExportPanel::describePart (const SongPart& part) const
{
    // By the bars it is in, all of it, as the playlist shows it.
    namespace said = words::exportPanel::parts;
    const auto& bars = part.asLoop;
    const auto isOneBar = bars.firstBar == bars.lastBar;

    if (part.isLoop)
        return isOneBar ? juce::String (said::loopInBar (bars.firstBar)) : juce::String (said::loopInBars (bars.firstBar, bars.lastBar));

    const auto& name = part.name.isNotEmpty() ? part.name : part.fileName;
    return isOneBar ? juce::String (said::sectionInBar (name, bars.firstBar))
                    : juce::String (said::sectionInBars (name, bars.firstBar, bars.lastBar));
}

void ExportPanel::partChosen()
{
    const auto* part = getPart();
    loopBox.setToggleState (part != nullptr && part->isLoop, juce::dontSendNotification);
    confirmedFile = juce::File(); // what was exported or asked about is another part's, whatever file is chosen for this one
    changeToItsFile();
    updateControls();
}

int ExportPanel::getFileNamePlace() const
{
    const auto item = partBox.getSelectedId() - 1; // the whole song is the first
    return item == 0 ? 0 : 2 * item - (isLooped() ? 0 : 1);
}

void ExportPanel::changeToItsFile()
{
    // Its own file, or the one chosen for it before, and its own folder of stems, where those of the last were to go.
    const auto* part = getPart();
    const auto proposed = part == nullptr ? songFile : getPartFile (songFile, isLooped() ? part->loopFileName : part->fileName);
    setFile (file.getSiblingFile (fileNames[getFileNamePlace()] + songFile.getFileExtension()));
    setFolder (folder.getSiblingFile (getStemsFolder (proposed).getFileName()));
}

ExportSettings ExportPanel::getSettings() const
{
    ExportSettings chosen;

    if (isSharing())
    {
        chosen.format = ExportSettings::Format::opus;
        chosen.sampleRate = opusSampleRate;
        chosen.stems = shareForm->includesStems(); // beside the song, not in its place
        return chosen;
    }

    chosen.format = getFormat();

    if (const auto* part = getPart())
        chosen.part = ExportPart { part->range, isLooped() };

    if (isExportingMidi())
        return chosen;

    chosen.sampleRate = getChoice (exportSampleRates, sampleRateBox);
    chosen.bitDepth = getChoice (exportBitDepths, bitDepthBox);
    chosen.bitRate = getChoice (exportBitRates, bitRateBox);
    chosen.truePeakCeiling = ceilingField.getValue();
    chosen.stems = isExportingStems();

    if (! chosen.stems && normalizeBox.getToggleState())
        chosen.loudnessTarget = targetField.getValue();

    return chosen;
}

void ExportPanel::setFile (const juce::File& newFile)
{
    file = newFile.withFileExtension (getFileSuffix (getFormat()));
    fileNames.set (getFileNamePlace(), file.getFileNameWithoutExtension()); // kept while another part is chosen
    updateTexts();
}

void ExportPanel::setFolder (const juce::File& newFolder)
{
    folder = newFolder;
    updateTexts();
}

void ExportPanel::readSettings()
{
    whatBox.setSelectedId (settings.get (Settings::exportStems) ? stemsID : songID, juce::dontSendNotification);
    formatBox.setSelectedId (findFormatID (settings.get (Settings::exportFormat)), juce::dontSendNotification);
    sampleRate = exportSampleRates[findID (exportSampleRates, settings.get (Settings::exportSampleRate)) - 1];
    bitDepthBox.setSelectedId (findID (exportBitDepths, settings.get (Settings::exportBitDepth)), juce::dontSendNotification);
    bitRateBox.setSelectedId (findID (exportBitRates, settings.get (Settings::exportBitRate)), juce::dontSendNotification);
    normalizeBox.setToggleState (settings.get (Settings::exportNormalize), juce::dontSendNotification);
    targetField.setValue (settings.get (Settings::exportLoudnessTarget), juce::dontSendNotification);
    ceilingField.setValue (settings.get (Settings::exportTruePeakCeiling), juce::dontSendNotification);
}

void ExportPanel::writeSettings()
{
    const auto chosen = getSettings();
    settings.set (Settings::exportStems, chosen.stems);
    settings.set (Settings::exportFormat, getChoice (formats, formatBox).word);
    settings.set (Settings::exportSampleRate, sampleRate); // the one chosen for the other formats, where an MP3 has half of it
    settings.set (Settings::exportBitDepth, chosen.bitDepth);
    settings.set (Settings::exportBitRate, chosen.bitRate);
    settings.set (Settings::exportNormalize, normalizeBox.getToggleState()); // kept for the song while stems export
    settings.set (Settings::exportLoudnessTarget, targetField.getValue());
    settings.set (Settings::exportTruePeakCeiling, ceilingField.getValue());
}

void ExportPanel::updateTexts()
{
    const auto* part = getPart();
    const auto* extent = getExtent();
    const auto loops = isLooped();
    const auto length = formatDuration (extent != nullptr ? extent->seconds : songSeconds);
    const auto tails = juce::roundToInt (tailSeconds);
    exportButton.setButtonText (isSharing() ? words::exportPanel::share::button : words::exportPanel::controls::exportFile);

    if (isSharing())
    {
        heading.setText (words::exportPanel::share::heading, juce::dontSendNotification);
        about.setText (shareForm->describe(), juce::dontSendNotification);
        return;
    }

    if (isExportingStems())
    {
        namespace said = words::exportPanel::about;
        const auto& names = getStemNames();
        const juce::String channels = text::joinList (names);
        heading.setText (words::exportPanel::labels::exportStems, juce::dontSendNotification);
        about.setText (names.isEmpty()   ? juce::String (part != nullptr ? words::exportPanel::texts::noChannelPlaysThere
                                                                         : words::exportPanel::texts::noChannelPlaysAnything)
                       : loops           ? juce::String (said::stemsOfLoop (channels, describePart (*part), length))
                       : part != nullptr ? juce::String (said::stemsOfPart (channels, describePart (*part), length))
                                         : juce::String (said::stems (channels, length)),
                       juce::dontSendNotification);
        hint.setText (words::exportPanel::labels::stemsKeepTheirLevels, juce::dontSendNotification);
        fileLabel.setText (words::exportPanel::labels::saveIn, juce::dontSendNotification);
        fileName.setText (words::exportPanel::where (folder.getFileName(), folder.getParentDirectory().getFileName()),
                          juce::dontSendNotification);
        fileName.setTooltip (folder.getFullPathName());
        return;
    }

    if (isExportingMidi())
    {
        namespace said = words::exportPanel::about;
        const auto& names = getNoteTracks();
        const juce::String tracks = text::joinList (names);
        heading.setText (words::exportPanel::labels::exportMidi, juce::dontSendNotification);
        about.setText (names.isEmpty()   ? juce::String (part != nullptr ? words::exportPanel::texts::noTrackPlaysNotesThere
                                                                         : words::exportPanel::texts::noTrackPlaysNotes)
                       : part != nullptr ? juce::String (said::midiOfPart (describePart (*part), length, tracks))
                                         : juce::String (said::midi (length, tracks)),
                       juce::dontSendNotification);
        hint.setText (words::exportPanel::labels::midiHasNoSound, juce::dontSendNotification);
    }
    else
    {
        heading.setText (part != nullptr ? words::exportPanel::labels::exportPart : words::exportPanel::labels::exportTheSong,
                         juce::dontSendNotification);
        about.setText (loops             ? juce::String (words::exportPanel::about::loop (describePart (*part), length))
                       : part != nullptr ? juce::String (words::exportPanel::about::part (tails, describePart (*part), length))
                                         : juce::String (words::exportPanel::about::song (tails, length)),
                       juce::dontSendNotification);
        hint.setText (words::exportPanel::labels::spotifyPlaysSongsAt, juce::dontSendNotification);
    }

    fileLabel.setText (words::exportPanel::labels::saveAs, juce::dontSendNotification);
    fileName.setText (words::exportPanel::where (file.getFileName(), file.getParentDirectory().getFileName()), juce::dontSendNotification);
    fileName.setTooltip (file.getFullPathName());
}

void ExportPanel::updateControls()
{
    if (isShowingSongs())
        return; // once it goes back

    const auto busy = isExporting();
    const auto stems = isExportingStems();
    const auto midi = isExportingMidi();
    const auto sharing = isSharing();
    const auto hasSound = ! midi && ! sharing; // a file of sound, whose choices these are
    const auto format = getChoice (formats, formatBox).format;
    const auto flac = format == ExportSettings::Format::flac;
    const auto mp3 = format == ExportSettings::Format::mp3;
    constexpr int floatID = numBitDepths; // 32-bit float, the last: WAV only

    bitDepthBox.setItemEnabled (floatID, ! flac);

    if (flac && bitDepthBox.getSelectedId() == floatID)
        bitDepthBox.setSelectedId (floatID - 1, juce::dontSendNotification);

    // An MP3 has a bit rate in place of a bit depth, and no sample rate over 48 kHz: half of one chosen over it, which comes
    // back with the other formats.
    for (int i = 0; i < numSampleRates; ++i)
        sampleRateBox.setItemEnabled (i + 1, ! mp3 || exportSampleRates[i] <= maxMp3SampleRate);

    sampleRateBox.setSelectedId (findID (exportSampleRates, mp3 && sampleRate > maxMp3SampleRate ? sampleRate / 2.0 : sampleRate),
                                 juce::dontSendNotification);

    for (auto* c : std::initializer_list<juce::Component*> { &bitDepthLabel, &bitDepthBox })
        c->setVisible (! mp3 && hasSound);

    for (auto* c : std::initializer_list<juce::Component*> { &bitRateLabel, &bitRateBox })
        c->setVisible (mp3 && hasSound);

    for (auto* c : std::initializer_list<juce::Component*> { &formatLabel, &formatBox, &sampleRateLabel, &sampleRateBox, &loudnessLabel,
                                                             &normalizeBox, &targetLabel, &targetField, &ceilingLabel, &ceilingField })
        c->setVisible (hasSound);

    // A share link has none of a file's choices, and its own in their place.
    for (auto* c : std::initializer_list<juce::Component*> { &partLabel, &partBox, &hint, &fileLabel, &fileName, &changeFileButton })
        c->setVisible (! sharing);

    loopBox.setVisible (getPart() != nullptr && ! midi);
    partBox.setEnabled (! busy && ! parts.empty());

    if (shareForm != nullptr)
    {
        shareForm->setVisible (sharing);
        shareForm->setBusy (busy);
    }

    for (auto* c : std::initializer_list<juce::Component*> { &whatBox, &loopBox, &formatBox, &sampleRateBox, &bitDepthBox, &bitRateBox,
                                                             &changeFileButton })
        c->setEnabled (! busy);

    normalizeBox.setEnabled (! busy && ! stems);
    const auto normalize = ! busy && ! stems && normalizeBox.getToggleState();

    for (auto* c : std::initializer_list<juce::Component*> { &targetLabel, &targetField, &ceilingLabel, &ceilingField })
        c->setEnabled (normalize);

    exportButton.setVisible (! busy);
    exportButton.setEnabled (sharing ? shareForm->canShare()
                             : stems ? ! getStemNames().isEmpty()
                             : midi  ? ! getNoteTracks().isEmpty()
                                     : true);
    exportButton.setTooltip (sharing ? shareForm->findWhyNot() : juce::String());
    closeButton.setButtonText (busy ? buttons::cancel : (exported ? buttons::close : buttons::cancel));
    closeButton.setTooltip (busy ? juce::String (sharing ? words::exportPanel::share::stops : words::exportPanel::texts::stopsTheExport)
                                 : juce::String());
    progressBar.setVisible (busy);
    resized();
}

void ExportPanel::chooseFile()
{
    if (isExportingStems())
    {
        // The stems' folder goes into the folder chosen, named as before.
        chooser = std::make_unique<juce::FileChooser> (words::exportPanel::texts::exportTheStemsInto, folder.getParentDirectory());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safeThis = juce::Component::SafePointer<ExportPanel> (this)] (const juce::FileChooser& c)
                              {
                                  if (safeThis != nullptr && c.getResult().isDirectory())
                                      safeThis->setFolder (getRealPath (c.getResult()).getChildFile (safeThis->folder.getFileName()));
                              });
        return;
    }

    chooser = std::make_unique<juce::FileChooser> (isExportingMidi() ? words::exportPanel::texts::exportTheNotesAs
                                                                     : words::exportPanel::texts::exportTheSongAs,
                                                   file, "*" + getFileSuffix (getFormat()));

    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [safeThis = juce::Component::SafePointer<ExportPanel> (this)] (const juce::FileChooser& c)
                          {
                              if (safeThis == nullptr || c.getResult() == juce::File())
                                  return;

                              safeThis->setFile (getRealPath (c.getResult()));

                              // The file chooser has asked already.
                              if (safeThis->file.existsAsFile())
                                  safeThis->confirmedFile = safeThis->file;
                          });
}

void ExportPanel::exportClicked()
{
    if (isSharing())
    {
        startSharing();
        return;
    }

    const auto destination = getDestination();

    if (! destination.exists() || destination == confirmedFile)
    {
        start();
        return;
    }

    askToReplace (destination,
                  [safeThis = juce::Component::SafePointer<ExportPanel> (this), asked = destination] (bool replace)
                  {
                      if (safeThis != nullptr && replace && safeThis->getDestination() == asked)
                      {
                          safeThis->confirmedFile = asked;
                          safeThis->start();
                      }
                  });
}

void ExportPanel::start()
{
    if (isExporting() || startExport == nullptr)
        return;

    const auto chosen = getSettings();
    const auto destination = getDestination();

    if (! isExportingMidi())
        writeSettings();

    showButton.setVisible (false);
    namespace said = words::exportPanel::status;
    setStatus (chosen.stems ? juce::String (said::exportingStems (getStemNames().size(), destination.getFileName()))
                            : juce::String (said::exportingSong (destination.getFileName())),
               &Palette::textMuted);
    progress = 0.0;

    running = startExport (chosen, destination,
                           [safeThis = juce::Component::SafePointer<ExportPanel> (this), chosen] (const ExportReport& report)
                           {
                               if (safeThis != nullptr)
                                   safeThis->finished (chosen, report);
                           });

    updateControls();
}

void ExportPanel::setStatus (const juce::String& text, juce::Colour Palette::* colour)
{
    status.setText (text, juce::dontSendNotification);
    setThemeColour (status, juce::Label::textColourId, colour);
}

std::optional<SharedSong> ExportPanel::describeSong()
{
    auto song = share->describe();
    song.title = shareForm->getSongTitle();
    song.version = shareForm->getVersionName();
    auto why = findWhyNotShared (song);

    // Its stems may have changed since the window opened, by the AI Assistant, say: from now on it says what there is.
    const auto withStems = shareForm->includesStems();
    const auto whyNoStems = findWhyNoStems (song);
    shareForm->setStems ((int) song.stems.size(), whyNoStems);

    if (! withStems)
        song.stems.clear();
    else if (why.isEmpty())
        why = whyNoStems;

    if (why.isNotEmpty())
    {
        shared (juce::Result::fail (why), {});
        return std::nullopt;
    }

    return song;
}

void ExportPanel::startSharing()
{
    if (isExporting() || startExport == nullptr || ! shareForm->canShare())
        return;

    shareForm->setSaidElsewhere ({});
    showButton.setVisible (false);

    if (! describeSong().has_value())
        return; // before a version is saved for it

    share->takeVersion (shareForm->getVersionName(),
                        [safeThis = juce::Component::SafePointer<ExportPanel> (this)] (bool go)
                        {
                            if (safeThis == nullptr)
                                return;

                            if (go)
                                safeThis->makeSound();
                            else
                                safeThis->cancel();
                        });
}

void ExportPanel::makeSound()
{
    const auto song = isExporting() ? std::nullopt : describeSong(); // which others may have changed while its version was waited for

    if (! song.has_value())
        return;

    auto chosen = getSettings();
    chosen.waveformBars = song->bars;
    progress = 0.0;
    namespace said = words::exportPanel::share;
    setStatus (song->stems.empty() ? juce::String (said::makingSound) : juce::String (said::makingSoundOfStems ((int) song->stems.size())),
               &Palette::textMuted);
    running = startExport (chosen, share->sharing.makeSoundFile(),
                           [safeThis = juce::Component::SafePointer<ExportPanel> (this), song = *song] (const ExportReport& report)
                           {
                               if (safeThis != nullptr)
                                   safeThis->soundExported (song, report);
                           });
    updateControls();
}

void ExportPanel::soundExported (SharedSong song, const ExportReport& report)
{
    running = nullptr;

    if (report.result.failed())
    {
        shared (report.result, {});
        return;
    }

    song.seconds = report.seconds;
    song.waveform = report.waveform;
    sentSong = std::move (song);
    sentNotices = report.notices;
    const SharedFiles files { .song = report.file, .stems = report.stems.getFirst() };
    const auto size = files.song.getSize() + (sentSong.stems.empty() ? 0 : files.stems.getSize());
    ProgressPanel::showWait (progressBar, shownWait, std::nullopt); // for a plug-in, if its export ended in one
    setStatus (words::exportPanel::share::sending (juce::File::descriptionOfSizeInBytes (size)), &Palette::textMuted);
    sending = share->sharing.send (
        sentSong, files, shareForm->getChosenLink(),
        [safeThis = juce::Component::SafePointer<ExportPanel> (this)] (const juce::Result& result, const SharedLink& link)
        {
            if (safeThis != nullptr)
                safeThis->shared (result, link);
        });
}

void ExportPanel::shared (const juce::Result& result, const SharedLink& link)
{
    if (asking)
    {
        ended.emplace (Ended { result, link });
        return;
    }

    sending = nullptr;
    namespace said = words::exportPanel::share;

    if (result.failed())
    {
        setStatus (said::failed (result.getErrorMessage()), &Palette::danger);
        shareForm->setSaidElsewhere (result.getErrorMessage());
    }
    else
    {
        exported = true;
        const auto isNew = shareForm->getChosenLink().isEmpty();
        const auto ends = describeDay (link.ends);
        saidOfLink = withNotices (isNew ? juce::String (said::done (ends)) : juce::String (said::doneMix (ends)), sentNotices);
        shareForm->showLink (link);
        shareForm->copyLink();
        setStatus (saidOfLink, getColourOf (sentNotices));

        if (share->onShared != nullptr)
            share->onShared (link, sentSong);
    }

    updateControls();
}

void ExportPanel::showSongs()
{
    if (isExporting() || isShowingSongs())
        return;

    for (auto* child : getChildren())
        if (child->isVisible())
            hidden.push_back (child);

    for (auto* child : hidden)
        child->setVisible (false);

    songsList = std::make_unique<SharedSongsPanel> (share->sharing, juce::String(), [this] { goBackFromSongs(); });
    addAndMakeVisible (*songsList);
    resized();

    if (songsList->isShowing())
        songsList->getList().grabKeyboardFocus();
}

void ExportPanel::goBackFromSongs()
{
    songsList->setVisible (false); // it goes with the next one: this may be a click on its own button

    for (auto* child : hidden)
        child->setVisible (true);

    hidden.clear();
    updateControls();

    if (shareForm->isShowing())
        shareForm->getListButton().grabKeyboardFocus();
}

void ExportPanel::letGo()
{
    running = nullptr;
    sending = nullptr;

    if (const auto held = std::exchange (ended, std::nullopt); held.has_value() && held->result.wasOk())
        share->sharing.takeBack (held->link);
}

void ExportPanel::cancel()
{
    letGo();
    setStatus (isSharing() ? words::exportPanel::share::cancelled : words::exportPanel::labels::exportCancelled, &Palette::textMuted);
    updateControls();
}

void ExportPanel::finished (const ExportSettings& chosen, const ExportReport& report)
{
    running = nullptr;

    if (report.result.failed())
    {
        namespace said = words::exportPanel::status;
        const auto why = report.result.getErrorMessage();
        setStatus (chosen.stems                                    ? juce::String (said::stemsFailed (why))
                   : chosen.format == ExportSettings::Format::midi ? juce::String (said::midiFailed (why))
                                                                   : juce::String (said::songFailed (why)),
                   &Palette::danger);
    }
    else
    {
        exported = true;
        exportedTo = report.file;
        confirmedFile = report.file; // exporting again replaces it without asking
        namespace said = words::exportPanel::status;
        juce::String done;

        if (chosen.stems)
        {
            const auto count = report.stems.size();
            const auto name = report.file.getFileName();
            const auto length = formatDuration (report.seconds);
            done = ! chosen.part.has_value() ? juce::String (said::stemsDone (count, name, length))
                   : chosen.part->loops      ? juce::String (said::stemsOfLoopDone (count, name, length))
                                             : juce::String (said::stemsOfPartDone (count, name, length));
        }
        else if (chosen.format == ExportSettings::Format::midi)
        {
            done = said::midiDone (report.noteTracks, report.file.getFileName(), formatDuration (report.seconds));
        }
        else
        {
            const auto name = report.file.getFileName();
            const auto length = formatDuration (report.seconds);
            done = report.integratedLufs > -100.0 ? juce::String (said::songDone (name, length, formatLoudness (report.integratedLufs),
                                                                                  formatTruePeak (report.truePeakDb)))
                                                  : juce::String (said::songDoneQuiet (name, length));

            if (const auto shortfall = getLoudnessShortfall (chosen, report); shortfall > 0.0)
                done = juce::String (said::shortOfTarget (done, juce::String (shortfall, 1)));
        }

        setStatus (withNotices (done, report.notices), getColourOf (report.notices));
    }

    showButton.setVisible (report.result.wasOk());
    updateControls();
}

void ExportPanel::tick()
{
    if (sending != nullptr)
        progress = 0.5 + 0.5 * sending->getProgress();

    if (running == nullptr) // nothing to look at between exports
        return;

    progress = running->getProgress() * (isSharing() ? 0.5 : 1.0); // the other half is the sending

    // A plug-in it has waited for as long as a hang takes live, named on the bar (known bug 42): Cancel is the user's.
    ProgressPanel::showWait (progressBar, shownWait, running->getWait());
}

void ExportPanel::lookAndFeelChanged()
{
    const auto& p = getPalette (*this);

    for (auto* label : { &about, &hint })
        label->setColour (juce::Label::textColourId, p.textMuted);

    setPrimary (exportButton, true);
}

void ExportPanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void ExportPanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);
    heading.setBounds (area.removeFromTop (32));
    about.setBounds (area.removeFromTop (aboutHeight));
    area.removeFromTop (Space::l);

    const auto row = [&area] (juce::Label& label, juce::Component& control, int width)
    {
        auto line = area.removeFromTop (controlHeight);
        label.setBounds (line.removeFromLeft (labelWidth));
        control.setBounds (line.removeFromLeft (width));
        area.removeFromTop (Space::s);
        return line;
    };

    row (whatLabel, whatBox, boxWidth + fieldWidth);

    if (shareForm != nullptr)
        shareForm->setBounds (area.withHeight (ShareForm::height)); // where the rows down to the file's are

    loopBox.setBounds (row (partLabel, partBox, boxWidth + fieldWidth).withTrimmedLeft (Space::s));

    if (! isExportingMidi()) // which has no sound, and no room for its choices
    {
        row (formatLabel, formatBox, boxWidth);

        auto sound = row (sampleRateLabel, sampleRateBox, fieldWidth).withTrimmedLeft (Space::l);
        const auto second = sound.removeFromLeft (secondLabelWidth);
        bitDepthLabel.setBounds (second);
        bitRateLabel.setBounds (second); // where the bit depth is, while an MP3 is chosen
        bitDepthBox.setBounds (sound.withWidth (boxWidth));
        bitRateBox.setBounds (bitDepthBox.getBounds());
        row (loudnessLabel, normalizeBox, boxWidth);

        auto levels = row (targetLabel, targetField, fieldWidth).withTrimmedLeft (Space::l);
        ceilingLabel.setBounds (levels.removeFromLeft (secondLabelWidth));
        ceilingField.setBounds (levels.withWidth (fieldWidth));
    }

    hint.setBounds (area.removeFromTop (hintHeight));
    area.removeFromTop (Space::s);

    auto fileRow = row (fileLabel, fileName, 0);
    changeFileButton.setBounds (fileRow.removeFromRight (buttonWidth));
    fileName.setBounds (fileRow.withTrimmedRight (Space::s));

    auto footer = area.removeFromBottom (controlHeight);
    area.removeFromBottom (Space::l);
    exportButton.setBounds (footer.removeFromRight (buttonWidth));
    footer.removeFromRight (Space::s);
    closeButton.setBounds (footer.removeFromRight (buttonWidth));
    showButton.setBounds (footer.removeFromLeft (juce::jmax (buttonWidth, showButton.getBestWidthForHeight (controlHeight))));

    area.removeFromTop (Space::s);

    if (isSharing())
        area.setTop (shareForm->getBottom() + Space::s); // whose rows reach further down than a file's

    if (progressBar.isVisible())
    {
        progressBar.setBounds (area.removeFromTop (controlHeight));
        area.removeFromTop (Space::s);
    }

    status.setBounds (area);

    if (songsList != nullptr)
        songsList->setBounds (getLocalBounds());
}
} // namespace phazite::ui
