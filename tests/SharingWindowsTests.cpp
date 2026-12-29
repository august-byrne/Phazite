// SPDX-License-Identifier: AGPL-3.0-or-later
// The windows of the songs shared by links: the Export window's share link (src/ui/shell/ExportPanel.h, ShareForm.h) and the
// list of the songs shared (SharedSongsPanel.h), with the app's service on a stand-in for the sharing server
// (SharingStandIn.h). What goes to the server and how its answers are read is in SharingTests.cpp; the command that opens the
// list, and what the main window gives the Export window, in MainWindowTests.cpp.
#include "ButtonIntentWalk.h"
#include "PaintCheck.h"
#include "SharingStandIn.h"
#include "TestClips.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/engine/AudioFiles.h"
#include "model/project/internal/Project.h"
#include "player/project/SharedSong.h"
#include "player/project/internal/Export.h"
#include "player/project/internal/SharedSong.h"
#include "services/Download.h"
#include "services/Settings.h"
#include "services/Sharing.h"
#include "ui/shell/ExportPanel.h"
#include "ui/shell/ShareForm.h"
#include "ui/shell/SharedSongsPanel.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using phazite::ExportReport;
using phazite::ExportSettings;
using phazite::SharedLink;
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
        if (const auto* label = dynamic_cast<juce::Label*> (child); label != nullptr && label->getText() == text)
        {
            const auto room = label->getBorderSize().subtractedFrom (label->getLocalBounds()).toFloat();
            const auto countLetters = [&label, &room] (float height)
            {
                juce::GlyphArrangement letters;
                letters.addFittedText (label->getFont(), label->getText(), 0.0f, 0.0f, room.getWidth(), height,
                                       label->getJustificationType(), (int) (height / label->getFont().getHeight()),
                                       label->getMinimumHorizontalScale());
                return letters.getNumGlyphs();
            };

            return countLetters (room.getHeight()) == countLetters (1000.0f);
        }

    return false;
}

// The app's service on the stand-in, on a computer that has shared songs before, or not.
struct Service
{
    explicit Service (bool hasShared)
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
    const juce::File keyFile = temp.folder.getChildFile ("Settings of a user, whose name is long").getChildFile ("Sharing key.txt");
    const juce::File sounds = temp.folder.getChildFile ("Sounds");
    phazite::test::SharingStandIn server;
    Sharing sharing { { .server = server.getAddress(), .keyFile = keyFile, .soundsFolder = sounds, .waitBetween = 1 } };

    void waitForList()
    {
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! sharing.isAsking(); }));
        phazite::test::dispatchPendingMessages(); // the change that says so
    }
};

// The Export window of a song of two bars (4 s), with Share link chosen where there is a server.
struct ShareWindow
{
    explicit ShareWindow (bool hasShared = false, std::function<void (Service&)> prepare = {})
        : service (hasShared)
    {
        phazite::askFileIdentity (sound); // as it is now, not as the test before left it (model/engine/AudioFiles.h)
        const auto track = phazite::ensureTracks (*song, 1)[0];

        for (const auto start : { 0.0, 2.0 })
            REQUIRE (phazite::test::addAudioClip (*song, track, "A", sound, start, 2.0).isValid());

        if (prepare != nullptr)
            prepare (service);

        panel = std::make_unique<ExportPanel> (
            settings, file, 4.0, juce::StringArray(),
            [this] (const ExportSettings& chosen, const juce::File& to, std::function<void (const ExportReport&)> onFinished)
            {
                exportedTo = to;
                return phazite::startExport (*song, to, chosen,
                                             [this, tell = std::move (onFinished)] (const ExportReport& report)
                                             {
                                                 ++exportsEnded;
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
                                 .listName = "Shared Songs..." });
        window.emplace (*panel, 560, 660);
        mouse.emplace (*panel);
        auto& form = *panel->getShareForm();
        form.copyText = [this] (const juce::String& text) { copied.add (text); };
        form.openPage = [this] (const juce::String& address) { opened.add (address); };
        CHECK_FALSE (service.sharing.isAsking()); // a song that goes to a file asks the server nothing
        panel->getWhatBox().setSelectedId (linkID, juce::sendNotificationSync);
        CHECK ((form.getCount() == "Looking...") == service.sharing.isAsking()); // one that goes there says so as it asks
        service.waitForList();
    }

    Service service;
    const juce::File sound = phazite::test::writeSound (service.temp.folder.getChildFile ("A.wav"), 2.0);
    const juce::File file = service.temp.folder.getChildFile ("Renders").getChildFile ("Song.wav");
    phazite::Song::Ptr song = phazite::createSong();
    phazite::Settings settings; // in memory
    bool hasTooManyBars = false;
    juce::File exportedTo; // the last export's file
    int exportsEnded = 0;
    juce::StringArray copied, opened;
    std::unique_ptr<ExportPanel> panel;
    std::optional<phazite::test::TestWindow> window;
    std::optional<phazite::test::Mouse> mouse;

    phazite::ui::ShareForm& form() { return *panel->getShareForm(); }
    void click (juce::Component& c) { mouse->click (panel->getLocalPoint (&c, c.getLocalBounds().getCentre())); }
    void clickShare() { click (panel->getExportButton()); }

    // In place of all that the field had, as typed or pasted: JUCE's field makes a space of a line break pasted into it.
    void type (juce::TextEditor& field, const juce::String& text)
    {
        field.selectAll();
        field.insertTextAtCaret (text);
        phazite::test::dispatchPendingMessages();
    }

    void waitUntilDone()
    {
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! panel->isExporting(); }));
        service.waitForList();
    }

    void waitUntilSent()
    {
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! service.server.getRequests ("PUT").empty(); }));
    }
};

// The list of the songs shared, over what is on the server.
struct SongsWindow
{
    explicit SongsWindow (bool hasShared, const std::function<void (Service&)>& prepare = {})
        : service (hasShared)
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
    CHECK (w.panel->getWhatBox().getNumItems() == 3);
    CHECK (w.panel->getWhatBox().getItemText (2) == "Share link: a page that plays it");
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
    CHECK (without.getWhatBox().getNumItems() == 2);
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
    CHECK (form.getLinkField().getText() == w.service.server.getAddress() + "/s/link-2");
    CHECK (form.getCount() == "2 of 25 songs");

    // Taken down in the list meanwhile: the link goes from here too, and the song can be shared again.
    w.service.sharing.stopSharing ("link-2");
    w.service.waitForList();
    CHECK_FALSE (form.getLinkField().isVisible());
    CHECK (w.panel->getStatus().isEmpty()); // which said that the link is copied
    CHECK (form.getCount() == "1 of 25 songs");
    CHECK (share.isEnabled());

    // Why a song wasn't shared stays said, though the link of the one before it goes meanwhile.
    w.clickShare();
    w.waitUntilDone();
    REQUIRE (form.getLinkField().getText().endsWith ("/s/link-3"));
    w.type (form.getVersionField(), "Softer still");
    w.service.server.refusals = { { "POST", "/links", 503, "uploads_off" } };
    w.clickShare();
    w.waitUntilDone();
    const auto why = w.panel->getStatus();
    CHECK (why.startsWith ("The song wasn't shared. "));
    w.service.sharing.stopSharing ("link-3");
    w.service.waitForList();
    CHECK_FALSE (form.getLinkField().isVisible());
    CHECK (w.panel->getStatus() == why);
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
    list->askToStop = [] (const SharedLink& song, const std::function<void (bool)>& answer) { answer (song.title == "Night Drive"); };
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
    auto wasSharing = false;
    w.panel->onClosedWhileExporting = [&wasSharing] (bool sharing) { wasSharing = sharing; };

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

    SUBCASE ("As its window closes")
    {
        w.service.server.holdsSound = true;
        w.clickShare();
        w.waitUntilSent();
        w.mouse.reset();
        w.window.reset();
        w.panel.reset();
        CHECK (wasSharing);
        CHECK (phazite::test::dispatchMessagesUntil ([&w] { return w.service.server.getSharedIDs().isEmpty(); }));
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
        CHECK (share.getTooltip().startsWith ("You already share as many songs as you can at a time.")); // no other name helps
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
                       s.server.add ("new", "Night Drive", -0.25, 4);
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
    CHECK (w.panel->describeSong (1) == "Night Drive, Mix, Shared on 14 Jan 2027, 4 notes, Ends in 30 days");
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
}
