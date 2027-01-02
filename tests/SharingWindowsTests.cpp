// SPDX-License-Identifier: AGPL-3.0-or-later
// The windows of the songs shared by links: the Export window's share link (src/ui/shell/ExportPanel.h, ShareForm.h) and the
// list of the songs shared (SharedSongsPanel.h), with the app's service on a stand-in for the sharing server
// (SharingStandIn.h). What goes to the server and how its answers are read is in SharingTests.cpp; the command that opens the
// list, and what the main window gives the Export window, in MainWindowTests.cpp.
#include "ButtonIntentWalk.h"
#include "PaintCheck.h"
#include "SharingStandIn.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestLabels.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Tempo.h"
#include "player/project/SharedSong.h"
#include "player/project/internal/Export.h"
#include "player/project/internal/ExportScope.h"
#include "player/project/internal/SharedSong.h"
#include "services/Download.h"
#include "services/Settings.h"
#include "services/Sharing.h"
#include "ui/components/DayText.h"
#include "ui/shell/ExportPanel.h"
#include "ui/shell/ShareForm.h"
#include "ui/shell/SharedSongsPanel.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using phazite::ExportReport;
using phazite::ExportSettings;
using phazite::SharedLink;
using phazite::SharedLinks;
using phazite::SharedSong;
using phazite::Sharing;
using phazite::ui::ExportPanel;
using phazite::ui::SharedSongsPanel;

namespace
{
constexpr int theSongID = 1, linkID = 3; // what the Export window exports, by its box, whose second is the stems

// Whether the label with this text shows all of it, rather than cut short with dots.
bool showsWhole (juce::Component& panel, const juce::String& text)
{
    for (auto* child : panel.getChildren())
        if (auto* label = dynamic_cast<juce::Label*> (child); label != nullptr && label->getText() == text)
            return phazite::test::showsWhole (*label);

    return false;
}

// Whether a list shows the whole name of what is chosen in it.
bool showsWhole (const juce::ComboBox& box)
{
    for (auto* child : box.getChildren())
        if (const auto* label = dynamic_cast<juce::Label*> (child))
            return label->getText() == box.getText()
                   && juce::GlyphArrangement::getStringWidth (label->getFont(), label->getText())
                          <= (float) label->getBorderSize().subtractedFrom (label->getLocalBounds()).getWidth();

    return false;
}

// What the project remembers of the link its song has: the versions of its mixes, the newest first, as the server said them last.
SharedLink makeLink (const juce::String& server, const juce::String& id, const juce::String& title, const juce::StringArray& versions)
{
    const auto now = juce::Time::getCurrentTime();
    SharedLink link { .id = id, .page = server + "/s/" + id, .ends = now + juce::RelativeTime::days (30.0) };

    for (int i = 0; i < versions.size(); ++i)
        link.mixes.push_back ({ .number = versions.size() - i, .title = title, .version = versions[i], .made = now, .ends = link.ends });

    return link;
}

// A folder whose path has as many letters as one may have, wherever the tests' own folder is, and these after them.
juce::File makeLongPath (const juce::File& folder, const juce::String& end)
{
    constexpr int most = 110;
    const juce::String name ("Settings of a user, whose name is long");
    return folder.getChildFile (
        name + juce::String::repeatedString ("g", juce::jmax (0, most - folder.getFullPathName().length() - name.length() - 1)) + end);
}

// The app's service on the stand-in, on a computer that has shared songs before, or not.
struct Service
{
    explicit Service (bool hasShared, const juce::String& pathsEnd = {})
        : keyFile (makeLongPath (temp.folder, pathsEnd).getChildFile ("Sharing key.txt"))
    {
        server.now = juce::Time::currentTimeMillis();

        if (hasShared)
        {
            REQUIRE (keyFile.create().wasOk());
            REQUIRE (keyFile.replaceWithText (juce::String::repeatedString ("k", 43)));
        }
    }

    const phazite::test::WithWeb web;
    phazite::test::TemporaryFolder temp;
    const juce::File keyFile;
    const juce::File sounds = temp.folder.getChildFile ("Sounds");
    phazite::test::SharingStandIn server;
    std::vector<SharedLink> remembered {}; // the song's, the last it went to first
    int rememberedMost = 0;                // and how many mixes each holds, where that was said
    Sharing sharing { { .server = server.getAddress(), .keyFile = keyFile, .soundsFolder = sounds, .waitBetween = 1 } };

    void waitForList()
    {
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! sharing.isAsking(); }));
        phazite::test::dispatchPendingMessages(); // the change that says so
    }
};

// The Export window of a song of two bars (4 s), with Share link chosen where there is a server. Its one track makes no stems;
// each of two or more is one.
struct ShareWindow
{
    explicit ShareWindow (bool hasShared = false, std::function<void (Service&)> prepare = {}, int numTracks = 1)
        : service (hasShared)
    {
        phazite::askFileIdentity (sound); // as it is now, not as the test before left it (model/engine/AudioFiles.h)

        for (const auto track : phazite::ensureTracks (*song, numTracks))
            for (const auto start : { 0.0, 2.0 })
                REQUIRE (phazite::test::addAudioClip (*song, track, "A", sound, start, 2.0).isValid());

        if (prepare != nullptr)
            prepare (service);

        songLinks = { .mostMixes = service.rememberedMost, .links = service.remembered };
        open();
        CHECK ((form().getCount() == "Looking...") == service.sharing.isAsking()); // one that goes there says so as it asks
        const auto now = juce::Time::getCurrentTime();
        const auto own = std::ranges::find_if (service.remembered, [&now] (const SharedLink& link) { return link.ends > now; });
        CHECK (form().getChosenLink() == (own != service.remembered.end() ? own->id : juce::String()));
        service.waitForList();
    }

    // The song's Export window, in the place of the one before it, with the links that the song has by then.
    void open()
    {
        mouse.reset();
        window.reset();
        panel.reset();
        panel = std::make_unique<ExportPanel> (
            settings, file, 4.0, juce::StringArray(),
            [this] (const ExportSettings& chosen, const juce::File& to, std::function<void (const ExportReport&)> onFinished)
            {
                exportedTo = to;
                return phazite::startExport (*song, to, chosen,
                                             [this, tell = std::move (onFinished)] (const ExportReport& report)
                                             {
                                                 ++exportsEnded;

                                                 if (holdsExport)
                                                     tellHeld = [tell, report] { tell (report); };
                                                 else
                                                     tell (report);
                                             });
            },
            ExportPanel::Share { .sharing = service.sharing,
                                 .title = "Night Drive",
                                 .version = {},
                                 .describe =
                                     [this]
                                 {
                                     auto described = phazite::describeForLink (*song);

                                     if (hasTooManyBars)
                                         described.bars.assign ((size_t) phazite::maxSharedBars + 2, 0.0);

                                     return described;
                                 },
                                 .listName = "Shared Songs...",
                                 .links = songLinks,
                                 .onShared =
                                     [this] (const SharedLink& link, const SharedSong& sent)
                                 {
                                     told.push_back (link);
                                     toldOf = sent;
                                     songLinks.addMix (link);
                                 },
                                 .takeVersion =
                                     [this] (const juce::String& mix, std::function<void (bool)> then)
                                 {
                                     CHECK_FALSE (panel->isExporting());
                                     taken.add (mix);

                                     if (holdsVersion)
                                         answerVersion = std::move (then);
                                     else
                                         then (true);
                                 },
                                 .keepsVersion = keepsVersion },
            phazite::getSongParts (*song));
        window.emplace (*panel, 560, 660);
        mouse.emplace (*panel);
        form().copyText = [this] (const juce::String& text) { copied.add (text); };
        form().openPage = [this] (const juce::String& address) { opened.add (address); };
        const auto numAsked = service.server.server.countRequests();
        panel->getWhatBox().setSelectedId (theSongID, juce::sendNotificationSync);
        CHECK (service.server.server.countRequests() == numAsked); // a song that goes to a file asks the server nothing
        panel->getWhatBox().setSelectedId (linkID, juce::sendNotificationSync);
    }

    Service service;
    const juce::File sound = phazite::test::writeSound (service.temp.folder.getChildFile ("A.wav"), 2.0);
    const juce::File file = service.temp.folder.getChildFile ("Renders").getChildFile ("Song.wav");
    phazite::Song::Ptr song = phazite::createSong();
    phazite::Settings settings; // in memory
    bool hasTooManyBars = false;
    bool keepsVersion = false; // the project would, as the window opens
    juce::StringArray taken;   // the mixes whose version was taken
    bool holdsVersion = false; // it waits for the plug-ins' settings, until answerVersion()
    std::function<void (bool)> answerVersion;
    juce::File exportedTo; // the last export's file
    int exportsEnded = 0;
    bool holdsExport = false; // the window hears that the sound is made only with tellHeld()
    std::function<void()> tellHeld;
    std::vector<SharedLink> told; // the links the project was told of
    SharedSong toldOf;            // and what is said of the song on the last
    SharedLinks songLinks;        // what it knows of them
    juce::StringArray copied, opened;
    std::unique_ptr<ExportPanel> panel;
    std::optional<phazite::test::TestWindow> window;
    std::optional<phazite::test::Mouse> mouse;

    phazite::ui::ShareForm& form() { return *panel->getShareForm(); }
    void click (juce::Component& c) { mouse->click (panel->getLocalPoint (&c, c.getLocalBounds().getCentre())); }
    void clickShare() { click (panel->getExportButton()); }

    // The sounds made to be sent, or what was played of them, which nobody else would delete.
    int countSounds() const { return service.sounds.getNumberOfChildFiles (juce::File::findFiles); }

    // In place of all that the field had, as typed or pasted: JUCE's field makes a space of a line break pasted into it.
    void type (juce::TextEditor& field, const juce::String& text)
    {
        field.selectAll();
        field.insertTextAtCaret (text);
        phazite::test::dispatchPendingMessages();
    }

    // The box's items from the first, a new link, on; and one of them chosen, as its menu does.
    juce::StringArray getChoices()
    {
        juce::StringArray items;

        for (int i = 0; i < form().getLinkBox().getNumItems(); ++i)
            items.add (form().getLinkBox().getItemText (i));

        return items;
    }

    void choose (const juce::String& item)
    {
        const auto index = getChoices().indexOf (item);
        REQUIRE (index >= 0);
        form().getLinkBox().setSelectedItemIndex (index, juce::sendNotificationSync);
    }

    void waitUntilDone()
    {
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! panel->isExporting(); }));
        service.waitForList();
    }

    void waitUntilSent (size_t howMany = 1) // files so far
    {
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return service.server.getRequests ("PUT").size() >= howMany; }));
    }
};

// The list of the songs shared, over what is on the server.
struct SongsWindow
{
    explicit SongsWindow (bool hasShared, const std::function<void (Service&)>& prepare = {}, const juce::String& pathsEnd = {})
        : service (hasShared, pathsEnd)
    {
        if (prepare != nullptr)
            prepare (service);

        panel = std::make_unique<SharedSongsPanel> (service.sharing, "File > Export Song");
        panel->getNow = [now = juce::Time (service.server.now)] { return now; };
        panel->askToStop = [this] (const SharedLink& song, std::function<void (bool)> answer)
        {
            asked.push_back (song);
            answer (stops);
        };
        panel->copyText = [this] (const juce::String& text) { copied.add (text); };
        panel->openPage = [this] (const juce::String& address) { opened.add (address); };
        window.emplace (*panel, SharedSongsPanel::width, SharedSongsPanel::height);
        mouse.emplace (*panel);
    }

    Service service;
    std::unique_ptr<SharedSongsPanel> panel;
    std::optional<phazite::test::TestWindow> window;
    std::optional<phazite::test::Mouse> mouse;
    std::vector<SharedLink> asked;
    bool stops = false; // the answer
    juce::StringArray copied, opened;

    void click (juce::Component& c) { mouse->click (panel->getLocalPoint (&c, c.getLocalBounds().getCentre())); }
};
} // namespace

//==============================================================================
TEST_CASE ("The Export window speaks of a share link only where there is a sharing server")
{
    ShareWindow w;
    CHECK (w.panel->getWhatBox().getNumItems() == 4);
    CHECK (w.panel->getWhatBox().getItemText (3) == "Share link: a page that plays it");
    CHECK (w.panel->isSharing());

    // Its own part in the place of a file's choices, whole and apart from the rest.
    CHECK (w.form().isVisible());
    CHECK_FALSE (w.panel->getFormatBox().isVisible());
    CHECK_FALSE (w.panel->getNormalizeBox().isVisible());
    CHECK (w.panel->getExportButton().getButtonText() == "Share");
    phazite::test::checkButtonIntents (*w.panel, "the export window, for a share link");
    phazite::test::checkChildrenApart (*w.panel);
    phazite::test::checkChildrenApart (w.form());
    phazite::test::checkPaints (*w.panel, "the export window, for a share link");
    CHECK (w.form().getCount() == "None yet");
    CHECK (w.form().getSongTitle() == "Night Drive");
    CHECK (w.form().getVersionName() == "Mix"); // no version has a name of its own
    CHECK (w.getChoices() == juce::StringArray { "A new link" });
    CHECK (w.form().getLinkBox().getText() == "A new link");
    CHECK_FALSE (w.form().getLinkBox().isEnabled()); // there is no other yet
    CHECK (w.form().getLinkBox().getTooltip() == "Once you've shared a song, its next mixes can go to the same link");
    CHECK (w.panel->getExportButton().isEnabled());
    CHECK (w.service.server.server.countRequests() == 0); // nothing before a first song is shared

    // A file's choices again, with its name as it was.
    w.panel->getWhatBox().setSelectedId (theSongID, juce::sendNotificationSync);
    CHECK (w.panel->getExportButton().getTooltip().isEmpty());
    CHECK_FALSE (w.form().isVisible());
    CHECK (w.panel->getFormatBox().isVisible());
    CHECK (w.panel->getExportButton().getButtonText() == "Export");
    CHECK (w.panel->getFile() == w.file);
    phazite::test::checkChildrenApart (*w.panel);

    // Without a server there is no word of it.
    ExportPanel without { w.settings, w.file, 4.0, {}, {} };
    CHECK (without.getWhatBox().getNumItems() == 3);
    CHECK (without.getShareForm() == nullptr);
}

TEST_CASE ("The Export window shares the song as a link, which it copies, shows and opens")
{
    ShareWindow w;
    auto& form = w.form();
    auto& share = w.panel->getExportButton();
    w.type (form.getTitleField(), "  Night Drive\n(live)  ");
    w.type (form.getVersionField(), "Louder drums");
    CHECK (form.getSongTitle() == "Night Drive (live)");

    // Nothing written, or nothing but spaces, is what it was.
    w.type (form.getTitleField(), "   ");
    w.type (form.getVersionField(), {});
    CHECK (form.getSongTitle() == "Night Drive");
    CHECK (form.getVersionName() == "Mix");
    w.type (form.getTitleField(), "  Night Drive\n(live)  ");
    w.type (form.getVersionField(), "Louder drums");
    CHECK_FALSE (form.getLinkField().isVisible());

    w.service.server.holdsSound = true;
    w.clickShare();
    CHECK (w.panel->isExporting());
    CHECK (w.panel->getStatus() == "Making the song's sound...");
    CHECK_FALSE (share.isVisible());
    CHECK_FALSE (form.getTitleField().isEnabled());
    CHECK_FALSE (w.panel->getWhatBox().isEnabled());
    CHECK (w.panel->getCloseButton().getButtonText() == "Cancel");
    CHECK (w.exportedTo.isAChildOf (w.service.sounds));

    w.waitUntilSent();
    CHECK (w.panel->isExporting());
    CHECK (w.panel->getStatus().startsWith ("Sending it ("));
    CHECK (phazite::test::runTimersUntil ([&] { return w.panel->getProgress() > 0.99; })); // the sending's half of it, too
    w.service.server.server.release();
    w.waitUntilDone();

    // The server has the song under the names given, with its bars and its waveform, and its sound.
    const auto made = w.service.server.getRequests ("POST");
    REQUIRE (made.size() == 1);
    const auto song = made[0].readBody();
    CHECK (song.find ("title")->asText() == juce::String ("Night Drive (live)"));
    CHECK (song.find ("version")->find ("name")->asText() == juce::String ("Louder drums"));
    CHECK (phazite::writeJson (*song.find ("bars")) == "[0.0,2.0,4.0]");
    CHECK (song.find ("waveform")->asText().value_or ("").length() > 80); // 32 slices of each bar, in base64
    const auto sent = w.service.server.getRequests ("PUT");
    REQUIRE (sent.size() == 1);
    CHECK (sent[0].body.substr (4, 4) == "ftyp"); // an MP4 file
    CHECK (sent[0].body.size() > 100'000);        // 4 s at 256 kbps

    // Its link is copied and shown, with how long it lasts, and is one of those shared.
    const auto page = w.service.server.getAddress() + "/s/link-1";
    CHECK (w.copied == juce::StringArray { page });
    CHECK (form.getLinkField().isVisible());
    CHECK (form.getLinkField().getText() == page);
    CHECK (form.getLinkField().isReadOnly());
    const auto ends = juce::Time (w.service.server.now) + juce::RelativeTime::days (30.0);
    CHECK (w.panel->getStatus() == "The link is copied, ready to paste. It ends on " + phazite::ui::describeDay (ends) + ".");
    CHECK (form.getCount() == "1 of 25 songs");
    CHECK (w.panel->getCloseButton().getButtonText() == "Close");
    phazite::test::checkChildrenApart (*w.panel);
    phazite::test::checkChildrenApart (form);

    // What is said of it stands under its row, apart from it.
    const auto labels = phazite::test::findAll<juce::Label> (*w.panel);
    const auto said = std::ranges::find (labels, w.panel->getStatus(), [] (const juce::Label* label) { return label->getText(); });
    REQUIRE (said != labels.end());
    CHECK ((*said)->getY() >= w.panel->getLocalArea (&form, form.getLinkField().getBounds()).getBottom() + phazite::ui::Space::s);
    phazite::test::checkPaints (*w.panel, "the export window with a link");
    w.click (form.getOpenButton());
    CHECK (w.opened == juce::StringArray { page });
    w.click (form.getCopyButton());
    CHECK (w.copied == juce::StringArray { page, page });

    // No copy of its sound stays, no file was made where a song exports to, and the next window starts with a file.
    CHECK (w.service.sounds.getNumberOfChildFiles (juce::File::findFiles) == 0);
    CHECK_FALSE (w.file.getParentDirectory().exists());
    CHECK (ExportPanel { w.settings, w.file, 4.0, {}, {} }.getWhatBox().getSelectedId() == theSongID);

    // The same again only under another name.
    CHECK_FALSE (share.isEnabled());
    CHECK (share.getTooltip().startsWith ("Shared under this title and version already"));
    w.type (form.getVersionField(), "Softer drums");
    CHECK (share.isEnabled());
    CHECK (share.getTooltip().isEmpty());
    w.service.server.holdsSound = false;
    w.clickShare();
    w.waitUntilDone();
    CHECK (w.service.server.getMixes ("link-1") == juce::StringArray { "Softer drums", "Louder drums" }); // on the same link
    CHECK (form.getLinkField().getText() == page);
    CHECK (w.panel->getStatus()
           == "The new mix is on the link, which is copied, ready to paste. It ends on " + phazite::ui::describeDay (ends) + ".");
    CHECK (w.copied.size() == 3);
    CHECK (form.getCount() == "1 of 25 songs");
    CHECK_FALSE (share.isEnabled());

    // Taken down in the list meanwhile: the link goes from here too, and the song can be shared again.
    w.service.sharing.stopSharing ("link-1");
    w.service.waitForList();
    CHECK_FALSE (form.getLinkField().isVisible());
    CHECK (w.panel->getStatus().isEmpty()); // which said that the link is copied
    CHECK (form.getCount() == "0 of 25 songs");
    CHECK (form.getChosenLink().isEmpty());
    CHECK (share.isEnabled());

    // Why a song wasn't shared stays said, though the link of the one before it goes meanwhile.
    w.clickShare();
    w.waitUntilDone();
    REQUIRE (form.getLinkField().getText().endsWith ("/s/link-2"));
    w.type (form.getVersionField(), "Softer still");
    w.service.server.refusals = { { "POST", "/mixes", 503, "uploads_off" } };
    w.clickShare();
    w.waitUntilDone();
    const auto why = w.panel->getStatus();
    CHECK (why.startsWith ("The song wasn't shared. "));
    w.service.sharing.stopSharing ("link-2");
    w.service.waitForList();
    CHECK_FALSE (form.getLinkField().isVisible());
    CHECK (w.panel->getStatus() == why);
}

TEST_CASE ("A share link takes the whole song, whatever part of it is chosen for a file")
{
    ShareWindow w;
    phazite::insertSection (*w.song, phazite::test::at (4.0), { .name = "Chorus", .length = phazite::test::lasting (4.0) });
    phazite::loopBeatRange (*w.song, 0.0, 4.0);
    w.open();
    auto& what = w.panel->getWhatBox();
    CHECK_FALSE (w.panel->getPartBox().isVisible());
    CHECK_FALSE (w.panel->getLoopBox().isVisible());

    // The song's loop, for a file: a link knows nothing of it.
    what.setSelectedId (theSongID, juce::sendNotificationSync);
    CHECK (w.panel->getPartBox().isVisible());
    w.panel->getPartBox().setSelectedId (2, juce::sendNotificationSync);
    REQUIRE (w.panel->getSettings().part.has_value());
    CHECK (w.panel->getLoopBox().isVisible());
    what.setSelectedId (linkID, juce::sendNotificationSync);
    CHECK (w.panel->getPart() == nullptr);
    CHECK_FALSE (w.panel->getSettings().part.has_value());
    CHECK_FALSE (w.panel->getPartBox().isVisible());
    CHECK_FALSE (w.panel->getLoopBox().isVisible());
    phazite::test::checkChildrenApart (*w.panel);

    // All of it: four seconds, in its two bars.
    w.clickShare();
    w.waitUntilDone();
    const auto made = w.service.server.getRequests ("POST");
    REQUIRE (made.size() == 1);
    CHECK (phazite::writeJson (*made[0].readBody().find ("bars")) == "[0.0,2.0,4.0]");
    CHECK (made[0].readBody().find ("seconds")->asNumber().value_or (0.0) >= 4.0);

    // And for a file it is the loop still.
    what.setSelectedId (theSongID, juce::sendNotificationSync);
    CHECK (w.panel->getPartBox().getSelectedId() == 2);
    REQUIRE (w.panel->getSettings().part.has_value());
    CHECK (w.panel->getSettings().part->loops);
}

TEST_CASE ("A song shared without one of its plug-ins says so beside its link, in a colour that stands out")
{
    const phazite::test::AppFontLook look; // whose letters' widths decide what fits
    ShareWindow w;
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // which plays it, and looks for its plug-ins
    phazite::setSong (context, w.song.get());
    const juce::ScopeGuard after { [&context] { phazite::setSong (context, nullptr); } };
    const auto track = phazite::getTrackIDs (*w.song)[0];
    phazite::setTrackName (*w.song, track, "Lead");

    {
        juce::PluginDescription plugin;
        plugin.name = "Serum";
        plugin.manufacturerName = "Elsewhere";
        plugin.pluginFormatName = "VST3";
        plugin.fileOrIdentifier = "C:/Plugins/Serum.vst3";
        plugin.uniqueId = 1234;
        const phazite::UndoStep step (*w.song, "Add Plug-in");
        REQUIRE (phazite::test::addPluginDevice (*w.song, track, plugin).isValid());
    }

    w.clickShare();
    w.waitUntilDone();
    const auto ends = juce::Time (w.service.server.now) + juce::RelativeTime::days (30.0);
    CHECK (w.panel->getStatus()
           == "The link is copied, ready to paste. It ends on " + phazite::ui::describeDay (ends)
                  + ".\nSerum (on Lead) isn't installed on this computer, so the song plays without it.");
    CHECK (w.panel->getStatusLabel().findColour (juce::Label::textColourId) == phazite::ui::getPalette (*w.panel).warning);
    CHECK (phazite::test::showsWhole (w.panel->getStatusLabel()));

    // It goes with its link.
    w.service.sharing.stopSharing ("link-1");
    w.service.waitForList();
    CHECK (w.panel->getStatus().isEmpty());
}

TEST_CASE ("A click on Share takes the song's version, named as the mix is, and then makes the sound in the same turn")
{
    const phazite::test::AppFontLook look; // whose letters' widths decide what fits
    ShareWindow w;
    const auto findHint = [&w]
    {
        for (auto* label : phazite::test::findAll<juce::Label> (w.form()))
            if (label->getText().startsWith ("The song goes as sound"))
                return label;

        return static_cast<juce::Label*> (nullptr);
    };

    // The window says that the project keeps it, and only where it would.
    REQUIRE (findHint() != nullptr);
    CHECK_FALSE (findHint()->getText().contains ("The project keeps this version"));
    CHECK (phazite::test::showsWhole (*findHint()));
    w.keepsVersion = true;
    w.open();
    REQUIRE (findHint() != nullptr);
    CHECK (findHint()->getText().contains ("The project keeps this version"));
    CHECK (phazite::test::showsWhole (*findHint()));

    w.type (w.form().getVersionField(), "Louder drums");
    CHECK (w.taken.isEmpty());
    w.clickShare();
    CHECK (w.taken.joinIntoString (", ") == "Louder drums");
    CHECK (w.panel->isExporting());
    w.waitUntilDone();
    REQUIRE (w.told.size() == 1);
    CHECK (w.told[0].mixes.front().version == "Louder drums");

    // Where a plug-in has still to give its settings the sound waits, and is of the song as it is then.
    w.type (w.form().getVersionField(), "Mix 2");
    w.holdsVersion = true;
    const auto numExports = w.exportsEnded;
    w.clickShare();
    CHECK (w.taken.joinIntoString (", ") == "Louder drums, Mix 2");
    CHECK_FALSE (w.panel->isExporting());
    phazite::test::dispatchPendingMessages();
    CHECK (w.exportsEnded == numExports);
    phazite::setTimeSignature (*w.song, { 2, 4 }); // by the AI Assistant, say
    w.answerVersion (true);
    CHECK (w.panel->isExporting());
    w.waitUntilDone();
    REQUIRE (w.told.size() == 2);
    const auto sent = w.service.server.getRequests ("POST", "/mixes");
    REQUIRE (sent.size() == 1);
    CHECK (phazite::writeJson (*sent[0].readBody().find ("bars")) == "[0.0,1.0,2.0,3.0,4.0]");
}

TEST_CASE ("A song isn't shared where the wait for its version is cancelled, or once it can't be, and has no version taken then")
{
    ShareWindow w;
    w.holdsVersion = true;
    w.clickShare();
    w.answerVersion (false);
    CHECK_FALSE (w.panel->isExporting());
    CHECK (w.panel->getStatus() == "Sharing canceled.");
    CHECK (w.panel->getExportButton().isEnabled());

    // One that became too long meanwhile, and one that is as the user clicks.
    w.clickShare();
    w.hasTooManyBars = true;
    w.answerVersion (true);
    CHECK_FALSE (w.panel->isExporting());
    CHECK (w.panel->getStatus().startsWith ("The song wasn't shared. "));
    CHECK (w.taken.size() == 2);
    w.clickShare();
    CHECK (w.panel->getStatus().startsWith ("The song wasn't shared. "));
    CHECK (w.taken.size() == 2);

    // The window closed meanwhile.
    w.hasTooManyBars = false;
    w.clickShare();
    CHECK (w.taken.size() == 3);
    w.mouse.reset();
    w.window.reset();
    w.panel.reset();
    w.answerVersion (true);
    phazite::test::dispatchPendingMessages();
    CHECK (w.exportsEnded == 0);
    CHECK (w.told.empty());
    CHECK (w.service.server.getRequests ("POST").empty());
}

TEST_CASE ("The song's next mix goes to the link it has, as the newest there, unless the user says otherwise")
{
    ShareWindow w (true,
                   [] (Service& s)
                   {
                       s.server.add ("alike-1", "Slow Burn", -20.0, 0);
                       s.server.add ("alike-2", "Slow Burn", -12.0, 2);
                       s.server.add ("night", "Night Drive (live)", -3.0, 4);
                       s.server.addMix ("night", "mix 2", -1.0);
                       s.server.add ("silent", "Third", 0.0, 0, false);
                       s.remembered = { makeLink (s.server.getAddress(), "night", "Night Drive", { "Mix" }) };
                   });
    auto& form = w.form();
    auto& share = w.panel->getExportButton();
    const auto getDay = [&w] (double day)
    { return phazite::ui::describeDay (juce::Time (w.service.server.now) + juce::RelativeTime::days (day)); };

    // Each link whose song can be heard, as its listeners know it, and the day where two read alike.
    CHECK (w.getChoices()
           == juce::StringArray { "A new link", "Night Drive (live) (mix 2)", "Slow Burn (Mix), " + getDay (-12.0),
                                  "Slow Burn (Mix), " + getDay (-20.0) });
    CHECK (form.getLinkBox().isEnabled());
    CHECK (form.getLinkBox().getTooltip() == "A new link, or one you already share, where the song goes as its newest mix");
    CHECK (form.getChosenLink() == "night");

    // It goes under the title the link has, and a version's name that no mix there has.
    CHECK (form.getTitleField().getText() == "Night Drive (live)");
    CHECK (form.getVersionField().getText() == "Mix 3");
    CHECK (w.panel->getAbout().contains ("as the newest mix to a link you already share"));
    CHECK (w.panel->getAbout().contains ("each until 30 days after you shared it. The notes stay"));
    CHECK (w.panel->getAbout().contains ("the link itself lasts another 30 days"));

    // A field left empty is what was proposed, and shows it.
    w.type (form.getVersionField(), {});
    CHECK (form.getVersionName() == "Mix 3");
    CHECK (form.getVersionField().getTextToShowWhenEmpty() == "Mix 3");
    CHECK (form.getTitleField().getTextToShowWhenEmpty() == "Night Drive (live)");
    phazite::test::checkChildrenApart (*w.panel);
    phazite::test::checkChildrenApart (form);

    w.clickShare();
    CHECK_FALSE (form.getLinkBox().isEnabled());
    CHECK (w.panel->describeStopping() == "The link won't get this mix.");
    w.waitUntilDone();
    CHECK (w.service.server.getRequests ("POST", "/links").empty());
    CHECK (w.service.server.getMixes ("night") == juce::StringArray { "Mix 3", "mix 2", "Mix" });
    CHECK (w.service.server.getNotes ("night").size() == 4);
    CHECK (w.panel->getStatus().startsWith ("The new mix is on the link, which is copied, ready to paste. It ends on "));
    CHECK (w.copied == juce::StringArray { w.service.server.getAddress() + "/s/night" });
    CHECK (form.getCount() == "4 of 25 songs"); // it takes no place of its own
    REQUIRE (w.told.size() == 1);
    CHECK (w.told[0].id == "night");
    CHECK (form.getLinkBox().isEnabled());
    CHECK (form.getLinkBox().getText() == "Night Drive (live) (Mix 3)");
    CHECK (form.getVersionName() == "Mix 3");
    CHECK_FALSE (share.isEnabled()); // the same again

    // A new link is another matter: under the project's own names, though the song is shared under them already.
    w.choose ("A new link");
    CHECK (form.getChosenLink().isEmpty());
    CHECK (form.getTitleField().getText() == "Night Drive");
    CHECK (form.getVersionName() == "Mix");
    CHECK (w.panel->getAbout().contains ("you get a link to a page that plays it"));
    CHECK (share.isEnabled());
    CHECK (form.getLinkField().getText().endsWith ("/s/night")); // the one just made, until there is another

    // What the user wrote stays as another link is chosen.
    w.type (form.getVersionField(), "For Anna");
    w.choose ("Slow Burn (Mix), " + getDay (-12.0));
    CHECK (form.getChosenLink() == "alike-2");
    CHECK (form.getSongTitle() == "Slow Burn");
    CHECK (form.getVersionName() == "For Anna");
    w.choose ("A new link");
    CHECK (form.getVersionName() == "For Anna");
    w.clickShare();
    CHECK (w.panel->describeStopping() == "It won't get a link.");
    w.waitUntilDone();
    CHECK (w.service.server.getMixes ("link-1") == juce::StringArray { "For Anna" });
    CHECK (w.panel->getStatus().startsWith ("The link is copied, ready to paste."));
    REQUIRE (w.told.size() == 2);
    CHECK (w.told[1].id == "link-1");
    CHECK (form.getChosenLink() == "link-1"); // where the next goes
}

TEST_CASE ("A song's stems go to its link only where the user says so, beside it, and nothing of them stays here")
{
    const phazite::test::AppFontLook look; // whose letters' widths decide what fits
    ShareWindow w (false, {}, 2);
    auto& form = w.form();
    auto& box = form.getStemsBox();
    CHECK (box.isEnabled());
    CHECK_FALSE (box.getToggleState());
    CHECK (box.getTooltip() == "Listeners can switch each of the 2 stems on and off, or hear it alone, in the newest mix on the link");
    CHECK (form.getHint().startsWith ("The song goes as sound, Opus at 256 kbps, "));
    phazite::test::checkButtonIntents (*w.panel, "the export window, for a share link that can have stems");

    // Left as it is, no word of them goes.
    w.clickShare();
    CHECK (w.panel->getStatus() == "Making the song's sound...");
    w.waitUntilDone();
    CHECK (w.service.server.getMixes ("link-1") == juce::StringArray { "Mix" });
    CHECK (w.service.server.getRequests ("POST")[0].readBody().find ("stems") == nullptr);
    CHECK (w.toldOf.title == "Night Drive");
    CHECK (w.toldOf.stems.empty());

    // Ticked, the window says what goes then, what listeners can do with it, and all of it can be read. The mix that is there
    // doesn't get them: why not, and what would, it says too.
    auto& share = w.panel->getExportButton();
    CHECK (share.getTooltip() == "Shared under this title and version already: change one of them to share the song again");
    CHECK_FALSE (box.getToggleState());
    w.click (box);
    CHECK (box.getToggleState());
    CHECK_FALSE (share.isEnabled());
    CHECK (share.getTooltip() == "Shared without its stems under this title and version: change one of them to share it with the stems");
    w.type (form.getVersionField(), "Louder");
    CHECK (share.isEnabled());

    for (const auto* said : { "The song and its 2 stems go as sound, ", "the stems' names and colors",
                              "Nothing else of the project is sent.", "Listeners can switch each stem on and off, and save it too." })
    {
        CAPTURE (std::string (said));
        CHECK (form.getHint().contains (said));
    }

    CHECK (showsWhole (form, form.getHint()));
    phazite::test::checkChildrenApart (*w.panel);
    phazite::test::checkChildrenApart (form);
    phazite::test::checkPaints (*w.panel, "the export window, for a share link with stems");

    w.service.server.holdsSound = true;
    w.clickShare();
    CHECK (w.panel->getStatus() == "Making the sound of the song and its 2 stems...");
    CHECK_FALSE (box.isEnabled());
    w.waitUntilSent (2);

    // Both files' size is said, and how much of both has gone.
    juce::int64 size = 0;

    for (const auto& file : w.service.sounds.findChildFiles (juce::File::findFiles, false))
        size += file.getSize();

    CHECK (w.countSounds() == 2);
    CHECK (w.panel->getStatus() == "Sending it (" + juce::File::descriptionOfSizeInBytes (size) + ")...");
    w.service.server.holdsSound = false;
    w.service.server.server.release();
    w.waitUntilDone();

    const auto sent = w.service.server.getRequests ("PUT");
    REQUIRE (sent.size() == 3);
    CHECK (sent[1].path.endsWith ("/link-1/mixes/2/sound"));
    CHECK (sent[2].path.endsWith ("/link-1/mixes/2/stems"));
    CHECK ((juce::int64) (sent[1].body.size() + sent[2].body.size()) == size);

    for (const auto& file : { sent[1], sent[2] })
        CHECK (file.body.substr (4, 4) == "ftyp"); // MP4 files

    CHECK (w.service.server.getMixes ("link-1") == juce::StringArray { "Louder with 2 stems", "Mix" });
    CHECK (share.getTooltip().startsWith ("Shared under this title and version already"));
    CHECK (w.countSounds() == 0);
    CHECK_FALSE (w.file.getParentDirectory().exists());

    // The project is told which track each of them is, which the server isn't.
    REQUIRE (w.toldOf.stems.size() == 2);
    REQUIRE (w.told.size() == 2);
    CHECK (w.told[1].mixes.front().stems == 2);

    for (size_t i = 0; i < 2; ++i)
    {
        const auto track = phazite::ensureTracks (*w.song, 2)[i];
        CHECK (w.toldOf.stems[i].track == track);
        CHECK (w.toldOf.stems[i].name == phazite::getTrackName (*w.song, track));
    }

    // The next mix has them too, as its listeners have them now; and a further link, as the user ticked the box.
    CHECK (box.isEnabled());
    CHECK (box.getToggleState());
    w.choose ("A new link");
    CHECK (box.getToggleState());
}

TEST_CASE ("The next mix for a link whose listeners have stems is offered with them, until the user says otherwise")
{
    const auto prepare = [] (Service& s)
    {
        s.server.add ("night", "Night Drive", -3.0, 4, true, 8);
        s.server.add ("slow", "Slow Burn", -12.0, 2);
        s.server.add ("old", "First Light", -20.0, 0, true, 3);
        s.server.addMix ("old", "Without them", -19.0); // for its newest mix has none
        s.remembered = { makeLink (s.server.getAddress(), "night", "Night Drive", { "Mix" }) };
    };
    ShareWindow w (true, prepare, 2);
    auto& form = w.form();
    auto& box = form.getStemsBox();
    REQUIRE (form.getChosenLink() == "night");
    CHECK (box.getToggleState()); // though what is remembered of the link says nothing of them
    CHECK (form.getHint().startsWith ("The song and its 2 stems go as sound"));

    for (const auto& [link, hasThem] : std::vector<std::pair<juce::String, bool>> { { "Slow Burn (Mix)", false },
                                                                                    { "Night Drive (Mix)", true },
                                                                                    { "First Light (Without them)", false },
                                                                                    { "Night Drive (Mix)", true },
                                                                                    { "A new link", false } })
    {
        CAPTURE (link.toStdString());
        w.choose (link);
        CHECK (box.getToggleState() == hasThem);
        CHECK (form.getHint().contains ("stems") == hasThem);
    }

    // What the user said holds for every link from then on.
    w.choose ("Night Drive (Mix)");
    w.click (box);
    CHECK_FALSE (box.getToggleState());
    w.choose ("Slow Burn (Mix)");
    w.choose ("Night Drive (Mix)");
    CHECK_FALSE (box.getToggleState());
    w.clickShare();
    w.waitUntilDone();
    CHECK (w.service.server.getMixes ("night") == juce::StringArray { "Mix 2", "Mix" });
    CHECK (w.service.server.getRequests ("PUT").size() == 1);
}

TEST_CASE ("A song that a link can't have the stems of says why, and is shared without them")
{
    struct Songs
    {
        int numTracks;
        juce::String why;
    };

    for (const auto& songs : { Songs { 1, "Stems need at least two tracks that play something." },
                               Songs { 33, "A link takes up to 32 stems, and this song has 33. Put some of its tracks into a bus." } })
    {
        CAPTURE (songs.numTracks);
        ShareWindow w (
            true,
            [] (Service& s)
            {
                s.server.add ("night", "Night Drive", -3.0, 0, true, 8);
                s.remembered = { makeLink (s.server.getAddress(), "night", "Night Drive", { "Mix" }) };
            },
            songs.numTracks);
        auto& box = w.form().getStemsBox();
        CHECK_FALSE (box.isEnabled());
        CHECK_FALSE (box.getToggleState()); // though the link's listeners have some now
        CHECK (box.getTooltip() == songs.why);
        CHECK (w.form().getHint().startsWith ("The song goes as sound"));
        w.click (box);
        CHECK_FALSE (w.form().includesStems());
    }

    // One whose tracks changed since the window opened, by the AI Assistant, say: it isn't shared without them unasked.
    ShareWindow w (false, {}, 2);
    auto& box = w.form().getStemsBox();
    w.click (box);
    REQUIRE (w.form().includesStems());
    phazite::setTrackMuted (*w.song, phazite::ensureTracks (*w.song, 2)[1], true);
    w.clickShare();
    CHECK_FALSE (w.panel->isExporting());
    CHECK (w.panel->getStatus() == "The song wasn't shared. Stems need at least two tracks that play something.");
    CHECK (w.exportsEnded == 0);
    CHECK_FALSE (box.isEnabled()); // from then on it says so
    CHECK_FALSE (box.getToggleState());
    CHECK (box.getTooltip() == "Stems need at least two tracks that play something.");
    CHECK (w.form().getHint().startsWith ("The song goes as sound"));
    w.clickShare();
    w.waitUntilDone();
    CHECK (w.service.server.getMixes ("link-1") == juce::StringArray { "Mix" });
}

TEST_CASE ("A song with more stems than it had as its window opened is shared with those it has, and the window says how many")
{
    ShareWindow w (false, {}, 2);
    w.click (w.form().getStemsBox());
    REQUIRE (w.form().getHint().startsWith ("The song and its 2 stems go as sound"));
    REQUIRE (phazite::test::addAudioClip (*w.song, phazite::ensureTracks (*w.song, 3)[2], "A", w.sound, 0.0, 2.0).isValid());
    w.clickShare();
    CHECK (w.panel->getStatus() == "Making the sound of the song and its 3 stems...");
    CHECK (w.form().getHint().startsWith ("The song and its 3 stems go as sound"));
    w.waitUntilDone();
    CHECK (w.service.server.getMixes ("link-1") == juce::StringArray { "Mix with 3 stems" });
}

TEST_CASE ("What goes with a song to its link can be read whole with its version and as many stems as there can be")
{
    const phazite::test::AppFontLook look;
    ShareWindow w (false, {}, phazite::maxSharedStems);
    w.keepsVersion = true;
    w.open();
    CHECK (showsWhole (w.form(), w.form().getHint()));
    w.click (w.form().getStemsBox());
    CHECK (w.form().getHint().startsWith ("The song and its 32 stems go as sound"));
    CHECK (w.form().getHint().contains ("The project keeps this version"));
    CHECK (showsWhole (w.form(), w.form().getHint()));
    phazite::test::checkChildrenApart (w.form());
}

TEST_CASE ("A mix for a link takes no place of the songs that can be shared")
{
    ShareWindow w (true,
                   [] (Service& s)
                   {
                       for (int i = 0; i < 25; ++i)
                           s.server.add ("song-" + juce::String (i), "Song " + juce::String (i), -i, 0);

                       s.remembered = { makeLink (s.server.getAddress(), "song-7", "Song 7", { "Mix" }) };
                   });
    auto& share = w.panel->getExportButton();
    CHECK (w.form().getCount() == "25 of 25 songs");
    CHECK (w.form().getProblem().isEmpty());
    CHECK (share.isEnabled());
    w.choose ("A new link");
    CHECK (w.form().getProblem().startsWith ("You already share as many songs as you can at a time."));
    CHECK_FALSE (share.isEnabled());
    w.choose ("Song 7 (Mix)");
    CHECK (w.form().getProblem().isEmpty());
    w.clickShare();
    w.waitUntilDone();
    CHECK (w.service.server.getMixes ("song-7") == juce::StringArray { "Mix 2", "Mix" });
}

TEST_CASE ("A link that has gone isn't chosen, and a song on its way there isn't sent to another")
{
    const auto prepare = [] (Service& s)
    {
        s.server.add ("other", "Slow Burn", -20.0, 0);
        s.server.add ("night", "Night Live", -3.0, 0);
        s.remembered = { makeLink (s.server.getAddress(), "night", "Night Live", { "Mix" }) };
    };

    SUBCASE ("Before the window asked")
    {
        ShareWindow w (true,
                       [] (Service& s)
                       {
                           s.server.add ("other", "Slow Burn", -20.0, 0);
                           s.remembered = { makeLink (s.server.getAddress(), "gone", "Night Live", { "Mix" }) };
                       });
        CHECK (w.getChoices() == juce::StringArray { "A new link", "Slow Burn (Mix)" });
        CHECK (w.form().getChosenLink().isEmpty());
        CHECK (w.form().getSongTitle() == "Night Drive"); // the project's own
        CHECK (w.form().getVersionName() == "Mix");
        CHECK (w.panel->getAbout().contains ("you get a link to a page that plays it"));
    }

    SUBCASE ("Another of the song's is there, which it went to before")
    {
        ShareWindow w (true,
                       [&prepare] (Service& s)
                       {
                           prepare (s);
                           const auto& address = s.server.getAddress();
                           s.remembered = { makeLink (address, "ended", "Night Live", { "Mix 3" }),
                                            makeLink (address, "gone", "Night Live", { "Mix 2" }),
                                            makeLink (address, "other", "Slow Burn", { "Mix" }),
                                            makeLink (address, "night", "Night Live", { "Mix" }) };
                           s.remembered[0].ends = juce::Time::getCurrentTime() - juce::RelativeTime::hours (1.0);
                           s.remembered[0].mixes[0].ends = s.remembered[0].ends;
                       });
        CHECK (w.form().getChosenLink() == "other");
        CHECK (w.form().getSongTitle() == "Slow Burn");

        SUBCASE ("Taken down once a mix has gone there")
        {
            w.clickShare();
            w.waitUntilDone();
            CHECK (w.form().getChosenLink() == "other");
            w.service.sharing.stopSharing ("other");
            w.service.waitForList();
            CHECK (w.form().getChosenLink().isEmpty()); // not the song's next, as that link was the user's choice
            CHECK (w.form().getSongTitle() == "Night Drive");
        }

        SUBCASE ("But not once the user chose: a new link, or one that goes then")
        {
            w.choose ("A new link");
            w.service.sharing.askForLinks();
            w.service.waitForList();
            CHECK (w.form().getChosenLink().isEmpty());
            w.choose ("Slow Burn (Mix)");
            w.service.sharing.stopSharing ("other");
            w.service.waitForList();
            CHECK (w.form().getChosenLink().isEmpty());
            CHECK (w.form().getSongTitle() == "Night Drive");
        }
    }

    SUBCASE ("Its sound never arrived, so nobody has it")
    {
        ShareWindow w (true,
                       [] (Service& s)
                       {
                           s.server.add ("night", "Night Live", 0.0, 0, false);
                           s.remembered = { makeLink (s.server.getAddress(), "night", "Night Live", { "Mix" }) };
                       });
        CHECK (w.getChoices() == juce::StringArray { "A new link" });
        CHECK (w.form().getChosenLink().isEmpty());
    }

    SUBCASE ("While the menu that offers it shows")
    {
        ShareWindow w (true, prepare);
        auto& box = w.form().getLinkBox();
        const auto night = box.getSelectedId();
        w.choose ("A new link");
        w.service.sharing.stopSharing ("night");
        w.service.waitForList();
        CHECK (w.getChoices() == juce::StringArray { "A new link", "Slow Burn (Mix)" });
        box.setSelectedId (night, juce::sendNotificationSync); // as the menu made before answers
        CHECK (w.form().getChosenLink().isEmpty());
        CHECK (box.getText() == "A new link");
    }

    SUBCASE ("While the song's sound is made")
    {
        ShareWindow w (true, prepare);
        w.holdsExport = true;
        w.clickShare();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&w] { return w.tellHeld != nullptr; }));
        w.service.sharing.stopSharing ("night");
        w.service.waitForList();
        CHECK (w.form().getCount() == "1 of 25 songs");
        CHECK (w.form().getChosenLink() == "night"); // as it was when the user clicked
        CHECK (w.form().getVersionName() == "Mix 2");
        w.tellHeld();
        w.waitUntilDone();
        CHECK (w.panel->getStatus() == "The song wasn't shared. This link has ended, or was taken down. Share the song on a new one.");
        CHECK (w.service.server.getRequests ("POST", "/links").empty());
        CHECK (w.told.empty());
        CHECK (w.copied.isEmpty());

        // Only now a new one, under the project's own names.
        CHECK (w.form().getChosenLink().isEmpty());
        CHECK (w.form().getSongTitle() == "Night Drive");
        CHECK (w.form().getVersionName() == "Mix");
        CHECK (w.panel->getAbout().contains ("you get a link to a page that plays it"));
        w.holdsExport = false;
        w.clickShare();
        w.waitUntilDone();
        CHECK (w.service.server.getMixes ("link-1") == juce::StringArray { "Mix" });
    }

    SUBCASE ("While the song's sound is made, which the user stops")
    {
        ShareWindow w (true, prepare);
        w.holdsExport = true;
        w.clickShare();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&w] { return w.tellHeld != nullptr; }));
        w.service.sharing.stopSharing ("night");
        w.service.waitForList();
        REQUIRE (w.form().getChosenLink() == "night");
        w.click (w.panel->getCloseButton()); // Cancel
        CHECK_FALSE (w.panel->isExporting());
        CHECK (w.getChoices() == juce::StringArray { "A new link", "Slow Burn (Mix)" }); // at once: nobody asks the server again
        CHECK (w.form().getChosenLink().isEmpty());
    }

    SUBCASE ("Not known, as the server doesn't answer: the one remembered stays chosen, and can be tried")
    {
        ShareWindow w (true,
                       [&prepare] (Service& s)
                       {
                           prepare (s);
                           s.server.refusals = { { "GET", "/links", 503, "try_again", 2 } }; // also after the mix was sent
                       });
        CHECK (w.form().getCount() == "Not known right now");
        CHECK (w.getChoices() == juce::StringArray { "A new link", "Night Live (Mix)" });
        CHECK (w.form().getChosenLink() == "night");
        w.type (w.form().getTitleField(), "Night Walk");
        w.clickShare();
        w.waitUntilDone();
        CHECK (w.service.server.getMixes ("night") == juce::StringArray { "Mix 2", "Mix" });

        // What it went under is what an empty field means from now on, though the list doesn't have it yet.
        CHECK (w.form().getCount() == "Not known right now");
        w.type (w.form().getTitleField(), {});
        CHECK (w.form().getSongTitle() == "Night Walk");
        CHECK_FALSE (w.panel->getExportButton().isEnabled()); // the same again
    }
}

TEST_CASE ("A mix for a link whose title isn't known goes there under the project's own")
{
    ShareWindow w (true,
                   [] (Service& s)
                   {
                       s.server.add ("night", {}, -3.0, 0);
                       s.remembered = { makeLink (s.server.getAddress(), "night", {}, { "Mix" }) };
                   });
    CHECK (w.form().getChosenLink() == "night");
    CHECK (w.form().getSongTitle() == "Night Drive");
    CHECK (w.form().getVersionName() == "Mix 2");
}

TEST_CASE ("The next mix on a link is proposed under a name that no mix there has")
{
    const auto propose = [] (const juce::String& given, const juce::StringArray& versions)
    { return phazite::ui::proposeVersion (given, makeLink ({}, "a", "Song", versions)); };

    CHECK (propose ("Mix", { "Mix" }) == "Mix 2");
    CHECK (propose ("Mix", { "Mix 2", "Mix" }) == "Mix 3");
    CHECK (propose ("Mix", { "Softer", "mix 3" }) == "Mix 4");
    CHECK (propose ("Mix", { "Mix 6", "Mix 5", "Mix 4", "Mix 3", "Mix 2" }) == "Mix 7"); // the first has gone from the link
    CHECK (propose ("Mix", { "Mix 99" }) == "Mix 100");
    CHECK (propose ("Mix", { "Louder drums" }) == "Mix");
    CHECK (propose ("Mix", { "Mixed", "A mix" }) == "Mix");

    // A version's own name stays, a number of its own too, unless that very one is there.
    CHECK (propose ("Louder drums", { "Mix" }) == "Louder drums");
    CHECK (propose ("Louder drums", { "louder drums" }) == "Louder drums 2");
    CHECK (propose ("Take 2", { "Take 3", "Take" }) == "Take 2");
    CHECK (propose ("Take 2", { "Take 3", "Take 2" }) == "Take 4");

    // A year or a tempo at its end is no number to count on from.
    CHECK (propose ("Live 2026", { "Live 2026" }) == "Live 2026 2");
    CHECK (propose ("House 128", { "House 128" }) == "House 128 2");
    CHECK (propose ("7", { "7" }) == "7 2");

    // One whose sound never came isn't there; and the longest still fits with its number.
    auto silent = makeLink ({}, "a", "Song", { "Mix" });
    silent.mixes[0].isReady = false;
    CHECK (phazite::ui::proposeVersion ("Mix", silent) == "Mix");
    const auto longest = juce::String::repeatedString ("a", phazite::maxSharedName);
    CHECK (propose (longest, { longest }) == juce::String::repeatedString ("a", phazite::maxSharedName - 4) + " 2");
}

TEST_CASE ("What a new mix does to its link is said whole, however long the names are")
{
    const phazite::test::AppFontLook look;
    const juce::String longest = juce::String::repeatedString ("Long name ", 10);
    ShareWindow w (true,
                   [&longest] (Service& s)
                   {
                       s.server.add ("night", longest, -10.0, 0);
                       s.remembered = { makeLink (s.server.getAddress(), "night", longest, { "Mix" }) };

                       for (int i = 2; i <= 4; ++i)
                           s.server.addMix ("night", longest + juce::String (i), -10.0 + i);
                   });

    // Four mixes: there is room for one more.
    CHECK (w.panel->getAbout().contains ("each until 30 days after you shared it. The notes stay"));
    CHECK (showsWhole (*w.panel, w.panel->getAbout()));
    w.clickShare();
    w.waitUntilDone();
    REQUIRE (w.service.server.getMixes ("night").size() == 5);

    // Five: the oldest makes room, by its name.
    CHECK (w.panel->getAbout().contains ("The oldest, \"Mix\", goes to make room. The notes stay"));
    CHECK (showsWhole (*w.panel, w.panel->getAbout()));
    w.type (w.form().getVersionField(), "Fifth");
    w.clickShare();
    CHECK (w.panel->describeStopping() == "The link won't get this mix. Its oldest one, \"Mix\", may already have made room for it.");
    w.waitUntilDone();
    CHECK (w.service.server.getMixes ("night").size() == 5);
    const auto cut = longest.substring (0, 47).trimEnd() + juce::String::charToString (0x2026);
    CHECK (w.panel->getAbout().contains ("The oldest, \"" + cut + "\", goes to make room."));
    CHECK (showsWhole (*w.panel, w.panel->getAbout()));
    w.type (w.form().getVersionField(), "Sixth");
    w.service.server.holdsSound = true;
    w.clickShare();
    CHECK (w.panel->describeStopping()
           == "The link won't get this mix. Its oldest one, \"" + cut + "\", may already have made room for it.");
    w.click (w.panel->getCloseButton()); // Cancel
    w.service.waitForList();
    w.service.server.holdsSound = false;
    phazite::test::checkPaints (*w.panel, "the export window, for a link with as many mixes as it holds");
    w.choose ("A new link");
    CHECK (showsWhole (*w.panel, w.panel->getAbout()));
}

TEST_CASE ("A link that holds no more mixes says which of them goes though the server can't list them, but not of one that has ended")
{
    const auto prepare = [] (Service& s)
    {
        s.server.add ("night", "Night Drive", -10.0, 0);

        for (int i = 2; i <= 5; ++i)
            s.server.addMix ("night", "Mix " + juce::String (i), -10.0 + i);

        s.server.refusals = { { "GET", "/links", 503, "try_again" } };
        s.remembered = { makeLink (s.server.getAddress(), "night", "Night Drive", { "Mix 5", "Mix 4", "Mix 3", "Mix 2", "Mix" }) };
    };

    {
        ShareWindow w (true,
                       [&prepare] (Service& s)
                       {
                           prepare (s);
                           s.rememberedMost = 5;
                       });
        CHECK (w.form().getCount() == "Not known right now");
        CHECK (w.panel->getAbout().contains ("The oldest, \"Mix\", goes to make room."));
    }

    {
        ShareWindow w (true,
                       [&prepare] (Service& s)
                       {
                           prepare (s);
                           s.rememberedMost = 5;
                           s.remembered[0].mixes.back().ends = juce::Time::getCurrentTime() - juce::RelativeTime::hours (1.0);
                       });
        CHECK (w.form().getChosenLink() == "night");
        CHECK_FALSE (w.panel->getAbout().contains ("goes to make room"));
        CHECK (w.form().getVersionName() == "Mix 6");
    }

    ShareWindow w (true, prepare); // how many it holds isn't known either
    CHECK_FALSE (w.panel->getAbout().contains ("goes to make room"));
}

TEST_CASE ("The next mix goes to the link just made though the server hasn't listed it yet, or can't")
{
    ShareWindow w (true, [] (Service& s) { s.server.add ("other", "Slow Burn", -20.0, 0); });
    auto& server = w.service.server;
    const auto shareWhileItIsAskedFor = [&w, &server]
    {
        server.answerListWith (phazite::test::ChatServer::Answer { .pieces = { R"({"most":25,)" }, .holds = true });
        w.clickShare();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&w] { return ! w.panel->isExporting(); }));
        REQUIRE (w.service.sharing.isAsking());
        CHECK (w.form().getChosenLink() == "link-1");
    };
    const auto shareTheNext = [&w, &server]
    {
        CHECK (w.form().getChosenLink() == "link-1");
        CHECK (w.form().getLinkBox().getText() == "Night Drive (Mix)");
        w.clickShare();
        w.waitUntilDone();
        CHECK (server.getRequests ("POST", "/links").size() == 1);
        CHECK (server.getMixes ("link-1").size() == 2);
    };

    SUBCASE ("Stopped, it goes there as it is sent again")
    {
        shareWhileItIsAskedFor();
        w.type (w.form().getVersionField(), "Softer");
        server.holdsSound = true;
        w.clickShare();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&server] { return server.getRequests ("PUT").size() == 2; }));
        server.answerListWith (std::nullopt);
        w.click (w.panel->getCloseButton()); // Cancel
        CHECK (w.form().getChosenLink() == "link-1");
        w.service.waitForList();
        server.holdsSound = false;
        shareTheNext();
    }

    SUBCASE ("Refused, it goes there as it is sent again")
    {
        shareWhileItIsAskedFor();
        w.type (w.form().getVersionField(), "Softer");
        server.refusals = { { "POST", "/mixes", 503, "try_again" } };
        w.clickShare();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&w] { return ! w.panel->isExporting(); }));
        CHECK (w.panel->getStatus().startsWith ("The song wasn't shared. "));
        server.answerListWith (std::nullopt);
        shareTheNext();
    }

    SUBCASE ("In the song's next Export window")
    {
        shareWhileItIsAskedFor();
        w.open();
        server.answerListWith (std::nullopt);
        shareTheNext();
    }

    SUBCASE ("In the next one, where the server can't list them at all")
    {
        server.refusals = { { "GET", "/links", 503, "try_again", 4 } };
        w.clickShare();
        w.waitUntilDone();
        CHECK (w.form().getChosenLink() == "link-1");
        w.open();
        w.service.waitForList();
        CHECK (w.form().getCount() == "2 of 25 songs"); // as far as is known
        shareTheNext();
    }
}

TEST_CASE ("The next mix goes to the link just made though the server couldn't list any so far")
{
    ShareWindow w (true, [] (Service& s) { s.server.refusals = { { "GET", "/links", 503, "try_again", 100 } }; });
    CHECK (w.getChoices() == juce::StringArray { "A new link" });
    w.clickShare();
    w.waitUntilDone();
    REQUIRE_FALSE (w.service.sharing.getLinks().has_value());
    CHECK (w.getChoices() == juce::StringArray { "A new link", "Night Drive (Mix)" });
    CHECK (w.form().getChosenLink() == "link-1");
    w.type (w.form().getVersionField(), "Softer");
    w.clickShare();
    w.waitUntilDone();
    CHECK (w.service.server.getMixes ("link-1") == juce::StringArray { "Softer", "Mix" });
}

TEST_CASE ("A click on Share sends the song where the window said, though that link has gone since")
{
    ShareWindow w (true,
                   [] (Service& s)
                   {
                       s.server.add ("night", "Night Drive", -3.0, 0);
                       s.remembered = { makeLink (s.server.getAddress(), "night", "Night Drive", { "Mix" }) };
                   });
    REQUIRE (w.form().getChosenLink() == "night");
    w.service.sharing.takeBack (w.service.sharing.getLinks()->links[0]); // which the window hasn't heard yet
    REQUIRE (w.service.sharing.getLinks()->links.empty());
    w.clickShare();
    CHECK (w.form().getChosenLink() == "night");
    w.waitUntilDone();
    CHECK (w.panel->getStatus() == "The song wasn't shared. This link has ended, or was taken down. Share the song on a new one.");
    CHECK (w.service.server.getRequests ("POST", "/links").empty());
}

TEST_CASE ("The links that a mix can go to read unlike each other, and whole in their box")
{
    const phazite::test::AppFontLook look;
    ShareWindow w (true,
                   [] (Service& s)
                   {
                       s.server.now = juce::Time (2026, 11, 28, 14, 5).toMilliseconds();
                       s.server.add ("night-1", "Night Drive", 0.0, 0);
                       s.server.add ("night-2", "Night Drive", -0.25, 0);
                       s.server.add ("night-3", "Night Drive", -5.0, 0);
                       s.server.add ("one", "Midnight in the Garden of Good and Evil (extended club version)", -1.0, 0);
                       s.server.addMix ("one", "Louder drums and a softer bass line, for Anna", -1.0);
                       s.server.add ("two", "Midnight in the Garden of Good and Evil (extended club version)", -2.0, 0);
                       s.server.addMix ("two", "Louder drums and a softer bass line, for Ben", -2.0);
                       s.server.add ("slow", "Slow Burn", -7.0, 0);
                   });
    const auto dots = juce::String::charToString (0x2026);
    CHECK (w.getChoices()
           == juce::StringArray { "A new link", "Night Drive (Mix), 28 Dec 2026, 14:05", "Night Drive (Mix), 28 Dec 2026, 08:05",
                                  "Midnight" + dots + " (Louder drums a" + dots + "), 27 Dec 2026",
                                  "Midnight" + dots + " (Louder drums a" + dots + "), 26 Dec 2026", "Night Drive (Mix), 23 Dec 2026",
                                  "Slow Burn (Mix)" });

    for (const auto& choice : w.getChoices())
    {
        CAPTURE (choice);
        w.choose (choice);
        CHECK (showsWhole (w.form().getLinkBox()));
    }

    // Alone under its names, a link needs no day.
    w.service.sharing.stopSharing ("two");
    w.service.waitForList();
    w.choose ("Midnight in the" + dots + " (Louder drums and a so" + dots + ")");
    CHECK (w.form().getChosenLink() == "one");
    CHECK (showsWhole (w.form().getLinkBox()));

    // And two with a time of day.
    w.service.server.addMix ("night-1", "Louder drums and a softer bass line", 0.0);
    w.service.server.addMix ("night-2", "Louder drums and a softer bass line", 0.0);
    w.service.sharing.askForLinks();
    w.service.waitForList();
    w.choose ("Night D" + dots + " (Louder dru" + dots + "), 28 Dec 2026, 14:05");
    CHECK (showsWhole (w.form().getLinkBox()));
}

TEST_CASE ("The Export window shows the songs shared in its own place, and goes back to the song as it was")
{
    ShareWindow w (true, [] (Service& s) { s.server.add ("old", "Slow Burn", -20.0, 1); });
    auto& form = w.form();
    w.clickShare();
    w.waitUntilDone();
    REQUIRE (form.getLinkField().getText().endsWith ("/s/link-1"));
    w.type (form.getVersionField(), "Louder drums");

    const auto getShown = [&w]
    {
        std::vector<const juce::Component*> shown;

        for (const auto* child : w.panel->getChildren())
            if (child->isVisible())
                shown.push_back (child);

        return shown;
    };
    const auto before = getShown();

    w.click (form.getListButton());
    REQUIRE (w.panel->isShowingSongs());
    auto* list = w.panel->getSongsList();
    CHECK (getShown() == std::vector<const juce::Component*> { list }); // nothing else for the Tab key or a screen reader
    CHECK (list->getBounds() == w.panel->getLocalBounds());
    CHECK (list->getList().hasKeyboardFocus (true));
    CHECK (list->getCloseButton().getButtonText() == "Back");
    w.service.waitForList();
    CHECK (getShown().size() == 1); // the form heard of the list too
    CHECK (list->getSummary().startsWith ("You share 2 of the 25 songs"));
    phazite::test::checkButtonIntents (*w.panel, "the export window, with the songs shared");
    phazite::test::checkChildrenApart (*w.panel);
    phazite::test::checkPaints (*w.panel, "the export window, with the songs shared");

    SUBCASE ("By its button")
    {
        w.click (list->getCloseButton());
    }

    SUBCASE ("By Escape, which closes no window then")
    {
        w.window->pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    }

    CHECK_FALSE (w.panel->isShowingSongs());
    CHECK (getShown() == before);
    CHECK (form.getListButton().hasKeyboardFocus (false));
    CHECK (form.getVersionName() == "Louder drums");
    CHECK (form.getLinkField().isVisible());

    // The song just shared taken down in the list: its link has gone from the form as well.
    w.click (form.getListButton());
    REQUIRE (w.panel->isShowingSongs());
    list = w.panel->getSongsList();
    list->askToStop = [] (const SharedLink& song, const std::function<void (bool)>& answer) { answer (song.getTitle() == "Night Drive"); };
    w.service.waitForList();
    w.click (list->getStopButton());
    w.service.waitForList();
    CHECK (list->getStatus() == "\"Night Drive\" is no longer shared.");
    w.click (list->getCloseButton());
    CHECK (form.getCount() == "1 of 25 songs");
    CHECK_FALSE (form.getLinkField().isVisible());
    CHECK (w.panel->getStatus().isEmpty());
    CHECK (w.panel->getExportButton().isEnabled());
    phazite::test::checkChildrenApart (*w.panel);

    // Not while the song is on its way.
    w.service.server.holdsSound = true;
    w.clickShare();
    w.waitUntilSent();
    CHECK_FALSE (form.getListButton().isEnabled());
}

TEST_CASE ("A song being shared is cancelled wherever it is, and nothing of it stays on the server")
{
    ShareWindow w;
    std::optional<ExportPanel::Stopped> stopped;
    w.panel->onClosedWhileExporting = [&stopped] (ExportPanel::Stopped what) { stopped = what; };

    SUBCASE ("As its sound is made")
    {
        w.clickShare();
        REQUIRE (w.panel->getStatus() == "Making the song's sound...");
        w.click (w.panel->getCloseButton());
        CHECK_FALSE (w.panel->isExporting());
        CHECK (w.panel->getStatus() == "Sharing canceled.");
        phazite::test::dispatchPendingMessages();
        CHECK (w.service.server.server.countRequests() == 0);
    }

    SUBCASE ("As it is sent")
    {
        w.service.server.holdsSound = true;
        w.clickShare();
        w.waitUntilSent();
        w.click (w.panel->getCloseButton());
        CHECK_FALSE (w.panel->isExporting());
        CHECK (w.panel->getStatus() == "Sharing canceled.");
        REQUIRE (phazite::test::dispatchMessagesUntil ([&w] { return w.service.server.getSharedIDs().isEmpty(); }));
        w.service.waitForList();
        CHECK (w.form().getCount() == "0 of 25 songs");
        CHECK_FALSE (w.form().getLinkField().isVisible());
        CHECK (w.panel->getExportButton().isEnabled());
    }

    SUBCASE ("As its stems are made and as they are sent, of which nothing stays here either")
    {
        ShareWindow s (false, {}, 2);
        s.click (s.form().getStemsBox());
        s.clickShare();
        REQUIRE (s.panel->getStatus() == "Making the sound of the song and its 2 stems...");
        s.click (s.panel->getCloseButton());
        CHECK_FALSE (s.panel->isExporting());
        CHECK (s.countSounds() == 0);
        CHECK (s.service.server.server.countRequests() == 0);

        s.service.server.holdsSound = true;
        s.clickShare();
        s.waitUntilSent();
        CHECK (s.countSounds() == 2);
        s.click (s.panel->getCloseButton());
        REQUIRE (phazite::test::dispatchMessagesUntil ([&s] { return s.service.server.getSharedIDs().isEmpty(); }));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&s] { return s.countSounds() == 0; }));
        CHECK (s.service.server.getRequests ("PUT", "/stems").empty());
        CHECK (s.copied.isEmpty());
    }

    SUBCASE ("As its window closes")
    {
        w.service.server.holdsSound = true;
        w.clickShare();
        w.waitUntilSent();
        w.mouse.reset();
        w.window.reset();
        w.panel.reset();
        CHECK (stopped == ExportPanel::Stopped::song);
        CHECK (phazite::test::dispatchMessagesUntil ([&w] { return w.service.server.getSharedIDs().isEmpty(); }));
    }

    SUBCASE ("As its window closes on the next mix for its link")
    {
        w.clickShare();
        w.waitUntilDone();
        w.copied.clear();
        w.type (w.form().getVersionField(), "Softer");
        w.service.server.holdsSound = true;
        w.clickShare();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&w] { return w.service.server.getRequests ("PUT").size() == 2; }));
        w.mouse.reset();
        w.window.reset();
        w.panel.reset();
        CHECK (stopped == ExportPanel::Stopped::mix);
        CHECK (phazite::test::dispatchMessagesUntil ([&w] { return w.service.server.getMixes ("link-1") == juce::StringArray { "Mix" }; }));
    }

    CHECK (w.copied.isEmpty());
}

TEST_CASE ("Escape asks before it stops a song being shared")
{
    ShareWindow w;
    auto asked = 0;
    auto stop = false;
    w.panel->askToStop = [&] (const std::function<void (bool)>& answer)
    {
        ++asked;
        answer (stop);
    };
    w.service.server.holdsSound = true;
    w.clickShare();
    w.waitUntilSent();

    // The keys are in a field of its own, which leaves Escape to the window.
    w.window->pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK (asked == 1);
    CHECK (w.panel->isExporting());
    stop = true;
    w.window->pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK (asked == 2);
    CHECK_FALSE (w.panel->isExporting());
    CHECK (w.panel->getStatus() == "Sharing canceled.");
}

TEST_CASE ("A song that is on the server before the window's question is answered waits for the answer")
{
    // It is the last that there is a place for, which the count says meanwhile, but not that no more can be shared.
    ShareWindow w (true,
                   [] (Service& s)
                   {
                       for (int i = 1; i < 25; ++i)
                           s.server.add ("song-" + juce::String (i), "Song " + juce::String (i), -i, 0);
                   });
    std::function<void (bool)> answer;
    w.panel->askToStop = [&answer] (const std::function<void (bool)>& tell) { answer = tell; };
    const auto ask = [&w, &answer]
    {
        w.clickShare();
        w.waitUntilSent();
        w.window->pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        REQUIRE (answer != nullptr);
        w.service.server.server.release();
    };

    SUBCASE ("It got there")
    {
        w.service.server.holdsSound = true;
        ask();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&w] { return w.form().getCount() == "25 of 25 songs"; }));
        CHECK (w.panel->isExporting());
        CHECK_FALSE (w.form().getLinkField().isVisible());
        CHECK (w.form().getProblem().isEmpty());
        CHECK (w.copied.isEmpty());

        SUBCASE ("Stopped, it is taken down again")
        {
            answer (true);
            CHECK_FALSE (w.panel->isExporting());
            CHECK (w.panel->getStatus() == "Sharing canceled.");
            CHECK (w.form().getProblem().isEmpty()); // at once, not only once the server has said so
            CHECK (w.panel->getExportButton().isEnabled());
            phazite::test::dispatchPendingMessages();
            CHECK (w.form().getCount() == "24 of 25 songs");
            REQUIRE (phazite::test::dispatchMessagesUntil ([&w] { return w.service.server.getSharedIDs().size() == 24; }));
            w.service.waitForList();
            CHECK (w.form().getCount() == "24 of 25 songs");
            CHECK_FALSE (w.form().getLinkField().isVisible());
            CHECK (w.copied.isEmpty());
            CHECK (w.panel->getExportButton().isEnabled());
        }

        SUBCASE ("Kept, its link is copied")
        {
            answer (false);
            CHECK_FALSE (w.panel->isExporting());
            CHECK (w.form().getLinkField().isVisible());
            CHECK (w.copied.size() == 1);
            CHECK (w.panel->getStatus().startsWith ("The link is copied, ready to paste."));
            CHECK (w.service.server.getSharedIDs().size() == 25);
        }

        SUBCASE ("Its window closed, it is taken down again")
        {
            w.mouse.reset();
            w.window.reset();
            w.panel.reset();
            CHECK (phazite::test::dispatchMessagesUntil ([&w] { return w.service.server.getSharedIDs().size() == 24; }));
            answer (false); // to a window that has gone
        }
    }

    SUBCASE ("Its sound couldn't be made, which is said then")
    {
        REQUIRE (w.service.sounds.create().wasOk()); // a file where the folder goes
        w.clickShare();
        w.window->pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        REQUIRE (answer != nullptr);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&w] { return w.exportsEnded == 1; }));
        CHECK (w.panel->isExporting()); // or a window closed now would say nothing of it
        CHECK_FALSE (w.panel->getStatus().contains ("wasn't shared"));
        answer (false);
        CHECK_FALSE (w.panel->isExporting());
        CHECK (w.panel->getStatus().startsWith ("The song wasn't shared. "));
        CHECK (w.service.server.getSharedIDs().size() == 24);
    }

    SUBCASE ("The server refused it, which is said then")
    {
        w.service.server.refusals = { { .method = "PUT", .status = 422, .error = "not_opus", .holds = true } };
        ask();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&w] { return w.service.server.getSharedIDs().size() == 24; }));
        w.service.waitForList();
        CHECK (w.panel->isExporting());
        CHECK_FALSE (w.panel->getStatus().contains ("wasn't shared"));
        answer (false);
        CHECK_FALSE (w.panel->isExporting());
        CHECK (w.panel->getStatus().startsWith ("The song wasn't shared. "));
        CHECK (w.panel->getExportButton().isEnabled());
    }
}

TEST_CASE ("The Export window says why the song isn't shared")
{
    SUBCASE ("The server refuses it")
    {
        ShareWindow w (false, [] (Service& s) { s.server.refusals = { { "POST", "/links", 409, "too_many" } }; });
        w.clickShare();
        w.waitUntilDone();
        CHECK (w.panel->getStatus()
               == "The song wasn't shared. You already share as many songs as you can at a time. Stop sharing one, or wait until one "
                  "ends.");
        CHECK (w.panel->getExportButton().isEnabled()); // to try again
        CHECK (w.panel->getCloseButton().getButtonText() == "Cancel");
        CHECK (w.copied.isEmpty());
    }

    SUBCASE ("The server can't be used at all: once, not beside the count of the songs too")
    {
        ShareWindow w (true,
                       [] (Service& s)
                       {
                           for (const auto* method : { "POST", "GET" })
                               s.server.refusals.push_back ({ method, "/links", 503, "try_again", 9 });
                       });
        const auto why = w.form().getProblem();
        CHECK (why.contains ("(it answered 503)"));
        CHECK (w.form().getCount() == "Not known right now");
        CHECK (w.panel->getExportButton().isEnabled()); // it may be over by then
        w.clickShare();
        CHECK (w.form().getProblem().isEmpty()); // while it is tried
        w.waitUntilDone();
        CHECK (w.panel->getStatus() == "The song wasn't shared. " + why);
        CHECK (w.form().getProblem().isEmpty());
        phazite::test::checkChildrenApart (*w.panel);
    }

    SUBCASE ("It has more than a link takes, which is told before anything is made")
    {
        ShareWindow w;
        w.hasTooManyBars = true;
        w.clickShare();
        CHECK_FALSE (w.panel->isExporting());
        CHECK (w.panel->getStatus().startsWith ("The song wasn't shared. "));
        CHECK (w.exportedTo == juce::File());
    }

    SUBCASE ("Its export failed")
    {
        ShareWindow w;
        REQUIRE (w.service.sounds.create().wasOk()); // a file where the folder goes
        w.clickShare();
        w.waitUntilDone();
        CHECK (w.panel->getStatus().startsWith ("The song wasn't shared. "));
        CHECK (w.service.server.server.countRequests() == 0);
    }

    SUBCASE ("As many are shared as can be")
    {
        ShareWindow w (true,
                       [] (Service& s)
                       {
                           for (int i = 0; i < 25; ++i)
                               s.server.add ("song-" + juce::String (i), "Song " + juce::String (i), -i, 0);
                       });
        CHECK (w.form().getCount() == "25 of 25 songs");
        CHECK (w.form().getProblem().startsWith ("You already share as many songs as you can at a time."));
        CHECK_FALSE (w.panel->getExportButton().isEnabled());
        phazite::test::checkChildrenApart (w.form());

        // Until one is taken down.
        w.service.sharing.stopSharing ("song-7");
        w.service.waitForList();
        CHECK (w.form().getCount() == "24 of 25 songs");
        CHECK (w.form().getProblem().isEmpty());
        CHECK (w.panel->getExportButton().isEnabled());
    }

    SUBCASE ("The last that can be is shared: its link stands where the reason would")
    {
        ShareWindow w (true,
                       [] (Service& s)
                       {
                           for (int i = 0; i < 24; ++i)
                               s.server.add ("song-" + juce::String (i), "Song " + juce::String (i), -1.0 - i, 0);
                       });
        auto& share = w.panel->getExportButton();
        w.clickShare();
        w.waitUntilDone();
        CHECK (w.form().getLinkField().isVisible());
        CHECK (w.form().getCount() == "25 of 25 songs");
        CHECK_FALSE (share.isEnabled());
        CHECK (share.getTooltip().startsWith ("Shared under this title and version already"));
        w.choose ("A new link");
        CHECK_FALSE (share.isEnabled());
        CHECK (share.getTooltip().startsWith ("You already share as many songs as you can at a time.")); // no other name helps
        CHECK (w.form().getProblem().isEmpty());                                                         // the link stands there still
        w.type (w.form().getVersionField(), "Louder drums");
        CHECK_FALSE (share.isEnabled());
        CHECK (share.getTooltip().startsWith ("You already share as many songs as you can at a time."));
        w.service.sharing.stopSharing ("song-7");
        w.service.waitForList();
        CHECK (share.isEnabled());
        CHECK (share.getTooltip().isEmpty());
    }

    SUBCASE ("The key to the songs shared can't be read, which is told before anything is made")
    {
        const phazite::test::AppFontLook look;
        ShareWindow w (true, [] (Service& s) { REQUIRE (s.keyFile.replaceWithText ("half a k")); });
        CHECK (w.form().getProblem().contains (w.service.keyFile.getFullPathName()));
        CHECK (showsWhole (w.form(), w.form().getProblem())); // what to do about it is its end
        CHECK (w.form().getCount() == "Not known right now");
        CHECK_FALSE (w.panel->getExportButton().isEnabled());
        CHECK (w.panel->getExportButton().getTooltip() == w.form().getProblem());

        // And which a file doesn't need.
        w.panel->getWhatBox().setSelectedId (theSongID, juce::sendNotificationSync);
        CHECK (w.panel->getExportButton().isEnabled());
        CHECK (w.panel->getExportButton().getTooltip().isEmpty());
    }

    SUBCASE ("Nothing reaches the web")
    {
        ShareWindow w;
        phazite::Download::setActingWithoutWeb (true);
        w.service.sharing.askForLinks();
        phazite::test::dispatchPendingMessages();
        CHECK (w.form().getProblem() == "Phazite needs libcurl to share songs, and this computer doesn't have it.");
        CHECK_FALSE (w.panel->getExportButton().isEnabled());
        phazite::Download::setActingWithoutWeb (false);
    }
}

//==============================================================================
TEST_CASE ("When a link ends is said by the days on the calendar")
{
    using phazite::ui::describeEnd;
    const juce::Time now (2027, 0, 14, 22, 30); // the 14th of January, 22:30

    CHECK (describeEnd (now, now) == "Ended");
    CHECK (describeEnd (now - juce::RelativeTime::minutes (1.0), now) == "Ended");
    CHECK (describeEnd ({ 2027, 0, 14, 23, 5 }, now) == "Ends today at 23:05");
    CHECK (describeEnd ({ 2027, 0, 15, 0, 1 }, now) == "Ends tomorrow at 00:01"); // an hour and a half from now
    CHECK (describeEnd ({ 2027, 0, 15, 23, 59 }, now) == "Ends tomorrow at 23:59");
    CHECK (describeEnd ({ 2027, 0, 16, 0, 0 }, now) == "Ends in 2 days");
    CHECK (describeEnd ({ 2027, 1, 13, 22, 30 }, now) == "Ends in 30 days");

    // Over the end of a month, a year and a February, and over each clock change of a year, where there are any.
    CHECK (describeEnd ({ 2027, 0, 1, 0, 0 }, { 2026, 11, 31, 23, 59 }) == "Ends tomorrow at 00:00");
    CHECK (describeEnd ({ 2027, 0, 28, 9, 0 }, { 2026, 11, 29, 23, 0 }) == "Ends in 30 days");
    CHECK (describeEnd ({ 2028, 2, 1, 9, 0 }, { 2028, 1, 28, 9, 0 }) == "Ends in 2 days"); // a leap year

    for (int day = 0; day < 365; ++day)
    {
        const auto from = juce::Time (2027, 0, 1, 12, 0) + juce::RelativeTime::days (day);
        CAPTURE (day);
        CHECK (describeEnd (from + juce::RelativeTime::days (30.0), from) == "Ends in 30 days");
    }
}

TEST_CASE ("The Shared Songs window lists the songs shared: how many of those there can be, their notes and when they end")
{
    const juce::Time now (2027, 0, 14, 12, 0); // the 14th of January, at noon
    SongsWindow w (true,
                   [&now] (Service& s)
                   {
                       s.server.now = now.toMilliseconds();
                       s.server.add ("old", "Slow Burn", -20.0, 1);
                       s.server.add ("silent", "Third", 0.0, 0, false);
                       s.server.add ("last", "First Light", -29.0, 0);
                       s.server.add ("new", "Night Drive", -0.25, 4, true, 8);
                   });
    CHECK (w.panel->getSummary() == "Looking up the songs you share...");
    CHECK (w.panel->getNumSongs() == 0);
    CHECK_FALSE (w.panel->getCopyButton().isEnabled());
    w.service.waitForList();

    CHECK (w.panel->getSummary()
           == "You share 4 of the 25 songs you can share at a time. Whoever has a song's link can listen and leave notes until it "
              "ends.");
    REQUIRE (w.panel->getNumSongs() == 4);
    CHECK (w.panel->describeSong (0) == "Third, Mix, Its sound hasn't arrived");
    CHECK (w.panel->describeSong (1) == "Night Drive, Mix, Shared on 14 Jan 2027, 8 stems, 4 notes, Ends in 30 days");
    CHECK (w.panel->describeSong (2) == "Slow Burn, Mix, Shared on 25 Dec 2026, 1 note, Ends in 10 days");
    CHECK (w.panel->describeSong (3) == "First Light, Mix, Shared on 16 Dec 2026, 0 notes, Ends tomorrow at 12:00");
    CHECK (w.panel->describeSong (4).isEmpty());
    phazite::test::checkButtonIntents (*w.panel, "the Shared Songs window");
    phazite::test::checkChildrenApart (*w.panel);
    phazite::test::checkPaints (*w.panel, "the Shared Songs window");

    // The newest is chosen. Its sound didn't arrive: it has no link to give away and no page to open, and can be taken down.
    CHECK (w.panel->getList().getSelectedRow() == 0);
    CHECK_FALSE (w.panel->getCopyButton().isEnabled());
    CHECK_FALSE (w.panel->getOpenButton().isEnabled());
    CHECK (w.panel->getStopButton().isEnabled());

    // Another chosen: its link copied, its page opened.
    w.panel->getList().selectRow (1);
    w.click (w.panel->getCopyButton());
    CHECK (w.copied == juce::StringArray { w.service.server.getAddress() + "/s/new" });
    CHECK (w.panel->getStatus() == "Copied the link to \"Night Drive\".");
    w.click (w.panel->getOpenButton());
    CHECK (w.opened == juce::StringArray { w.service.server.getAddress() + "/s/new" });

    // Each says more under the pointer.
    auto* model = w.panel->getList().getListBoxModel();
    CHECK (model->getTooltipForRow (0) == "Its link plays nothing, and goes by itself within an hour");
    CHECK (model->getTooltipForRow (3) == "Ends on 15 Jan 2027 at 12:00");
    CHECK (model->getTooltipForRow (4).isEmpty());
}

TEST_CASE ("A song shared with several mixes is listed by the newest one there, with how many there are and how many notes are done")
{
    const juce::Time now (2027, 0, 14, 12, 0); // the 14th of January, at noon
    const auto tick = [] (Service& s, const juce::String& id, int howMany)
    {
        auto notes = s.server.getNotes (id);
        REQUIRE ((int) notes.size() >= howMany);

        for (int i = 0; i < howMany; ++i)
            notes[(size_t) i].isDone = true;

        s.server.setNotes (id, notes);
    };
    SongsWindow w (true,
                   [&] (Service& s)
                   {
                       s.server.now = now.toMilliseconds();
                       s.server.add ("night", "Night Drive", -20.0, 3, true, 4);
                       s.server.addMix ("night", "Softer drums", -2.0, true, 2);
                       s.server.addMix ("night", "Still on its way", 0.0, false, 3); // its stems can't be heard either
                       tick (s, "night", 2);
                       s.server.add ("slow", "Slow Burn", -25.0, 2);
                       tick (s, "slow", 2);
                       s.server.add ("one", "First Light", -26.0, 1);
                       tick (s, "one", 1);
                   });
    w.service.waitForList();
    REQUIRE (w.panel->getNumSongs() == 3);
    CHECK (w.panel->describeSong (0)
           == "Night Drive, Softer drums, 2 mixes, the newest shared on 12 Jan 2027, 2 stems, 3 notes, 2 done, Ends in 28 days");
    CHECK (w.panel->describeSong (1) == "Slow Burn, Mix, Shared on 20 Dec 2026, 2 notes, all done, Ends in 5 days");
    CHECK (w.panel->describeSong (2) == "First Light, Mix, Shared on 19 Dec 2026, 1 note, done, Ends in 4 days");
    CHECK (w.panel->getCopyButton().isEnabled());
    phazite::test::checkPaints (*w.panel, "the Shared Songs window, with several mixes of a song");

    // Told to stop, all of it goes, which is asked with the song's name.
    w.stops = true;
    w.click (w.panel->getStopButton());
    REQUIRE (w.asked.size() == 1);
    CHECK (w.asked[0].getTitle() == "Night Drive");
    w.service.waitForList();
    CHECK (w.service.server.getSharedIDs() == juce::StringArray { "one", "slow" });
}

TEST_CASE ("The Shared Songs window stops sharing a song once told to, and the next is chosen")
{
    SongsWindow w (true,
                   [] (Service& s)
                   {
                       for (int i = 0; i < 3; ++i)
                           s.server.add ("song-" + juce::String (i), "Song " + juce::String (i), -i, i);
                   });
    w.service.waitForList();
    w.panel->getList().selectRow (1);

    // Kept.
    w.click (w.panel->getStopButton());
    REQUIRE (w.asked.size() == 1);
    CHECK (w.asked[0].id == "song-1");
    CHECK (w.asked[0].notes == 1);
    CHECK (w.panel->getStatus().isEmpty());
    CHECK (w.panel->getStopButton().isEnabled());
    CHECK (w.service.server.getRequests ("DELETE").empty());

    // Stopped.
    w.stops = true;
    w.click (w.panel->getStopButton());
    CHECK (w.panel->getStatus() == "Stopping \"Song 1\"...");
    CHECK_FALSE (w.panel->getStopButton().isEnabled());
    w.service.waitForList();
    CHECK (w.service.server.getSharedIDs() == juce::StringArray { "song-0", "song-2" });
    CHECK (w.panel->getStatus() == "\"Song 1\" is no longer shared.");
    REQUIRE (w.panel->getNumSongs() == 2);
    CHECK (w.panel->getList().getSelectedRow() == 1);
    CHECK (w.panel->describeSong (1).startsWith ("Song 2, "));
    CHECK (w.panel->getStopButton().isEnabled());

    // The last of them, by the Delete key.
    w.panel->getList().grabKeyboardFocus();
    w.window->pressKey (juce::KeyPress (juce::KeyPress::deleteKey));
    w.service.waitForList();
    CHECK (w.panel->getNumSongs() == 1);
    CHECK (w.panel->getList().getSelectedRow() == 0);

    // One that couldn't be stopped stays, and why is said.
    w.service.server.refusals = { { "DELETE", "song-0", 503, "try_again" } };
    w.click (w.panel->getStopButton());
    w.service.waitForList();
    CHECK (w.panel->getNumSongs() == 1);
    CHECK (w.panel->getStatus().isEmpty());
    CHECK (w.panel->getSummary().contains ("(it answered 503)"));
}

TEST_CASE ("The Shared Songs window says whole what became of a song, however long its title")
{
    const phazite::test::AppFontLook look;

    for (const auto& title :
         { juce::String ("Night Drive"), juce::String ("Summer Nights (feat. Somebody Else) - Extended Club Mix, Second Master"),
           juce::String::repeatedString ("Summer Nights ", 14) + "End", juce::String::repeatedString ("m", 200) })
    {
        CAPTURE (title);
        SongsWindow w (true, [&title] (Service& s) { s.server.add ("song", title, 0.0, 0); });
        w.service.waitForList();
        w.click (w.panel->getCopyButton());
        CHECK (w.panel->getStatus() == "Copied the link to \"" + title + "\".");
        CHECK (showsWhole (*w.panel, w.panel->getStatus()));
        phazite::test::checkChildrenApart (*w.panel);

        w.stops = true;
        w.click (w.panel->getStopButton());
        CHECK (w.panel->getStatus() == "Stopping \"" + title + "\"...");
        CHECK (showsWhole (*w.panel, w.panel->getStatus()));
        w.service.waitForList();
        CHECK (w.panel->getStatus() == "\"" + title + "\" is no longer shared.");
        CHECK (showsWhole (*w.panel, w.panel->getStatus()));
        phazite::test::checkChildrenApart (*w.panel);
    }
}

TEST_CASE ("The Shared Songs window says how to share a first song, and why it can't list them")
{
    SUBCASE ("None shared yet: nobody is asked")
    {
        SongsWindow w (false);
        phazite::test::dispatchPendingMessages();
        CHECK (w.panel->getSummary()
               == "You share no songs yet. To share one, use File > Export Song and choose \"Share link: a page that plays it\".");
        CHECK_FALSE (w.panel->getCopyButton().isEnabled());
        CHECK_FALSE (w.panel->getAgainButton().isVisible());
        CHECK (w.service.server.server.countRequests() == 0);
        phazite::test::checkPaints (*w.panel, "the Shared Songs window with none");
    }

    SUBCASE ("None shared yet, in the Export window, where the song can be")
    {
        ShareWindow w;
        w.click (w.form().getListButton());
        REQUIRE (w.panel->isShowingSongs());
        CHECK (w.panel->getSongsList()->getSummary() == "You share no songs yet.");
    }

    SUBCASE ("The server has trouble, until it is asked again")
    {
        SongsWindow w (true,
                       [] (Service& s)
                       {
                           s.server.refusals = { { "GET", "/links", 503, "try_again" } };
                           s.server.add ("song", "Song", 0.0, 0);
                       });
        w.service.waitForList();
        CHECK (w.panel->getSummary().contains ("(it answered 503)"));
        REQUIRE (w.panel->getAgainButton().isVisible());
        phazite::test::checkChildrenApart (*w.panel);
        w.click (w.panel->getAgainButton());
        w.service.waitForList();
        CHECK (w.panel->getSummary().startsWith ("You share 1 of the 25 songs"));
        CHECK_FALSE (w.panel->getAgainButton().isVisible());
        phazite::test::checkChildrenApart (*w.panel);
    }

    SUBCASE ("Its key can't be read, which it says to the end")
    {
        const phazite::test::AppFontLook look;
        SongsWindow w (true, [] (Service& s) { REQUIRE (s.keyFile.replaceWithText ("half a k")); });
        CHECK (w.panel->getSummary().contains (w.service.keyFile.getFullPathName()));
        CHECK (w.panel->getAgainButton().isVisible());
        CHECK (showsWhole (*w.panel, w.panel->getSummary()));
        phazite::test::checkChildrenApart (*w.panel);
    }

    SUBCASE ("And however long the key's path is, wherever the lines then break")
    {
        const phazite::test::AppFontLook look;

        // A letter more each time, over a line's width of them (no more, as Windows' paths have at most 259 letters).
        for (int letters = 0; letters <= 45; ++letters)
        {
            CAPTURE (letters);
            SongsWindow w (
                true, [] (Service& s) { REQUIRE (s.keyFile.replaceWithText ("half a k")); }, juce::String::repeatedString ("m", letters));
            CHECK (w.panel->getSummary().contains (w.service.keyFile.getFullPathName()));
            CHECK (showsWhole (*w.panel, w.panel->getSummary()));
        }
    }
}
