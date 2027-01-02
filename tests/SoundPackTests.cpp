// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite Sounds: downloaded only when the user asks, checked against the release Phazite pins, and unpacked into the
// folder of packs, where the browser finds them (docs/design.md, section 11).
#include "SoundPackTestHelpers.h"
#include "TestCataloguePacks.h"
#include "TestPacks.h"
#include "services/CatalogueInstalls.h"

#include <atomic>
#include <memory>

using phazite::SoundPack;
using phazite::test::TemporaryFolder;
using phazite::test::waitForSoundPack;

TEST_CASE ("The release of Phazite Sounds that Phazite pins is a GitHub release over HTTPS, with its SHA-256")
{
    const auto release = SoundPack::getPinnedRelease();
    CHECK (release.name == juce::String ("Phazite Sounds"));
    CHECK (release.version.getIntValue() >= 1);
    CHECK (release.zip.toString (false).startsWith ("https://github.com/august-byrne/phazite-sounds/releases/download/v" + release.version
                                                    + "/"));
    CHECK (release.page.toString (false).startsWith ("https://github.com/august-byrne/phazite-sounds/releases/"));
    CHECK (release.size > 0);
    CHECK (release.sha256.length() == 64);
    CHECK (release.sha256.containsOnly ("0123456789abcdef"));

    // Documents/Phazite/Packs.
    CHECK (SoundPack::getDefaultPacksFolder().getFileName() == juce::String ("Packs"));
}

TEST_CASE ("Phazite Sounds download from the release's address and install into the folder of packs")
{
    phazite::test::PackRelease source;
    TemporaryFolder packs;
    SoundPack pack (packs.folder, source.release);
    CHECK (pack.getState() == SoundPack::State::notInstalled);
    CHECK_FALSE (pack.isInstalled());

    pack.download();
    REQUIRE (waitForSoundPack (pack));
    CHECK (pack.getError() == juce::String());
    CHECK (pack.getState() == SoundPack::State::installed);
    CHECK (pack.isInstalled());
    CHECK (pack.getFolder() == packs.folder.getChildFile ("Phazite Sounds"));
    CHECK (pack.getFolder().getChildFile ("Drums/Kick.wav").existsAsFile());

    // Nothing else is left: neither the download nor what it was unpacked into.
    juce::StringArray left;

    for (const auto& entry : juce::RangedDirectoryIterator (packs.folder, false, "*", juce::File::findFilesAndDirectories))
        left.add (entry.getFile().getFileName());

    CHECK (left == juce::StringArray { "Phazite Sounds" });

    // The next time Phazite opens, it is installed.
    const SoundPack again (packs.folder, source.release);
    CHECK (again.getState() == SoundPack::State::installed);
    CHECK (again.isInstalled());
}

TEST_CASE ("A download that isn't the release Phazite pins is refused, and nothing is installed")
{
    phazite::test::PackRelease source;
    TemporaryFolder packs;
    auto release = source.release;
    release.sha256 = juce::String::repeatedString ("0", 64); // as if the file had changed on the way
    SoundPack pack (packs.folder, release);

    pack.download();
    REQUIRE (waitForSoundPack (pack));
    CHECK (pack.getState() == SoundPack::State::failed);
    CHECK (pack.getError().contains ("damaged"));
    CHECK_FALSE (pack.isInstalled());
    CHECK_FALSE (pack.getFolder().exists());

    // A missing file is refused too.
    release = source.release;
    release.zip = juce::URL (source.temp.folder.getChildFile ("Missing.zip"));
    SoundPack missing (packs.folder, release);
    missing.download();
    REQUIRE (waitForSoundPack (missing));
    CHECK (missing.getState() == SoundPack::State::failed);
    CHECK_FALSE (missing.isInstalled());
}

TEST_CASE ("Phazite Sounds install from a zip downloaded by hand, if it is the release's own file")
{
    phazite::test::PackRelease source;
    TemporaryFolder packs;
    SoundPack pack (packs.folder, source.release);

    // Another zip is refused, even one with the pack in it.
    phazite::test::writeSound (source.folder.getChildFile ("Drums/Snare.wav"), 0.3);
    const auto other = phazite::test::zipFolder (source.folder, source.temp.folder.getChildFile ("Other.zip"), "Phazite Sounds/");
    pack.installFromFile (other);
    REQUIRE (waitForSoundPack (pack));
    CHECK (pack.getState() == SoundPack::State::failed);
    CHECK (pack.getError().contains ("isn't Phazite Sounds 1"));
    CHECK_FALSE (pack.isInstalled());

    // The release's own file installs.
    pack.installFromFile (source.zip);
    REQUIRE (waitForSoundPack (pack));
    CHECK (pack.getState() == SoundPack::State::installed);
    CHECK (pack.getFolder().getChildFile ("Loops/Break 120 BPM.wav").existsAsFile());
}

TEST_CASE ("A release whose zip doesn't hold the pack, or reaches outside its folder, installs nothing")
{
    TemporaryFolder temp, packs;

    // The right file, but with another pack in it, under its own folder.
    const auto otherPack = phazite::test::writePack (temp.folder.getChildFile ("other"), "Other Sounds");
    const auto wrongZip = phazite::test::zipFolder (otherPack, temp.folder.getChildFile ("Wrong.zip"), "Other Sounds/");
    SoundPack wrong (packs.folder, phazite::test::makeRelease (wrongZip));
    wrong.installFromFile (wrongZip);
    REQUIRE (waitForSoundPack (wrong));
    CHECK (wrong.getState() == SoundPack::State::failed);
    CHECK (wrong.getError().contains ("doesn't hold Phazite Sounds"));
    CHECK_FALSE (wrong.getFolder().exists());

    // A file in it that would land outside the folder it is unpacked into.
    const auto escapingZip = temp.folder.getChildFile ("Escaping.zip");

    {
        juce::ZipFile::Builder builder;
        builder.addEntry (std::make_unique<juce::MemoryInputStream> ("outside", 7, false), 0, "../outside.txt",
                          juce::Time::getCurrentTime());
        juce::FileOutputStream out (escapingZip);
        REQUIRE (builder.writeToStream (out, nullptr));
    }

    SoundPack escaping (packs.folder, phazite::test::makeRelease (escapingZip));
    escaping.installFromFile (escapingZip);
    REQUIRE (waitForSoundPack (escaping));
    CHECK (escaping.getState() == SoundPack::State::failed);
    CHECK_FALSE (packs.folder.getChildFile ("outside.txt").exists());
    CHECK_FALSE (packs.folder.getChildFile ("Phazite Sounds (installing)").exists());
    CHECK_FALSE (escaping.isInstalled());
}

//==============================================================================
TEST_CASE ("Phazite pins two packs, Phazite Sounds then Phazite Grand Piano, each a GitHub release over HTTPS with its SHA-256")
{
    const auto releases = SoundPack::getPinnedReleases();
    REQUIRE (releases.size() == 2);
    CHECK (releases[0].name == SoundPack::getPinnedRelease().name);
    CHECK (releases[1].name == SoundPack::getGrandPianoRelease().name);

    const auto piano = SoundPack::getGrandPianoRelease();
    CHECK (piano.name == juce::String ("Phazite Grand Piano"));
    CHECK (piano.version == juce::String ("1"));
    CHECK (piano.zip.toString (false)
           == juce::String ("https://github.com/august-byrne/phazite-sounds/releases/download/grand-piano-v1/Phazite-Grand-Piano-1.zip"));
    CHECK (piano.page.toString (false) == juce::String ("https://github.com/august-byrne/phazite-sounds/releases/tag/grand-piano-v1"));
    CHECK (piano.size == 76886189);
    CHECK (piano.sha256 == juce::String ("7054eb72925ebba09f2c5995bca9be251a5dfae6a7e72297c3c67578c0fb86fe"));

    for (const auto& release : releases)
    {
        CAPTURE (release.name);
        CHECK (release.about.isNotEmpty());
        CHECK (release.sha256.length() == 64);
        CHECK (release.sha256.containsOnly ("0123456789abcdef"));
    }

    // The list the app holds: both, Phazite Sounds first, each in a folder of its own.
    TemporaryFolder packs;
    const phazite::SoundPacks list (packs.folder);
    REQUIRE (list.size() == 2);
    CHECK (&list.getPhaziteSounds() == &list[0]);
    CHECK (list.find ("Phazite Grand Piano") == &list[1]);
    CHECK (list.find ("Elsewhere") == nullptr);
    CHECK (list[1].getFolder() == packs.folder.getChildFile ("Phazite Grand Piano"));
    CHECK (list[1].getState() == SoundPack::State::notInstalled);
}

TEST_CASE ("Two packs download at once, each checked and unpacked into its own folder, and one's failure leaves the other alone")
{
    phazite::test::PackServer server;
    phazite::test::PackRelease sounds;
    phazite::test::PianoPackRelease piano;
    auto broken = piano.release;
    broken.name = "Broken Pack";
    broken.zip = juce::URL ("https://example.com/broken.zip");
    broken.sha256 = juce::String::repeatedString ("0", 64);

    auto soundsRelease = sounds.release;
    soundsRelease.zip = juce::URL ("https://example.com/sounds.zip");
    auto pianoRelease = piano.release;
    pianoRelease.zip = juce::URL ("https://example.com/piano.zip");
    server.answer (soundsRelease.zip, sounds.zip);
    server.answer (pianoRelease.zip, piano.zip);
    server.answer (broken.zip, piano.zip);

    TemporaryFolder packs;
    phazite::SoundPacks list (packs.folder, { soundsRelease, pianoRelease }, server.getOpener());
    auto& extra = list.add (broken);
    CHECK (&list.add (broken) == &extra); // the same name: the one there
    REQUIRE (list.size() == 3);

    list[0].download();
    list[1].download();
    CHECK (list[0].getState() == SoundPack::State::downloading);
    CHECK (list[1].getState() == SoundPack::State::downloading);
    REQUIRE (waitForSoundPack (list[0]));
    REQUIRE (waitForSoundPack (list[1]));
    CHECK (list[0].getState() == SoundPack::State::installed);
    CHECK (list[1].getState() == SoundPack::State::installed);
    CHECK (packs.folder.getChildFile ("Phazite Sounds/Drums/Kick.wav").existsAsFile());
    CHECK (packs.folder.getChildFile ("Phazite Grand Piano/Grand Piano.sfz").existsAsFile());
    CHECK (packs.folder.getChildFile ("Phazite Grand Piano/Samples/C4.wav").existsAsFile());

    extra.download();
    REQUIRE (waitForSoundPack (extra));
    CHECK (extra.getState() == SoundPack::State::failed);
    CHECK_FALSE (extra.getFolder().exists());
    CHECK (list[0].getState() == SoundPack::State::installed);
    CHECK (list[1].getState() == SoundPack::State::installed);

    juce::StringArray left;

    for (const auto& entry : juce::RangedDirectoryIterator (packs.folder, false, "*", juce::File::findFilesAndDirectories))
        left.add (entry.getFile().getFileName());

    left.sort (true);
    CHECK (left == juce::StringArray { "Phazite Grand Piano", "Phazite Sounds" });
}

TEST_CASE ("Where Phazite can't use the web, packs given a stand-in for it download as anywhere, and a pack without one says it can't")
{
    const phazite::test::WithoutWeb withoutWeb;
    REQUIRE_FALSE (phazite::Download::canUseWeb());

    // The piano's pack and a catalogue's pack, at web addresses that only the stand-in answers.
    phazite::test::PackServer server;
    phazite::test::PianoPackRelease piano;
    const phazite::test::StandInPackRelease strings;
    server.answer (piano.served.zip, piano.zip);
    server.answer (strings.servedRelease.zip, strings.zip);
    TemporaryFolder packs;
    phazite::SoundPacks list (packs.folder, { piano.served, strings.servedRelease }, server.getOpener(),
                              phazite::PluginInstalls::deleteInstead);

    for (int i = 0; i < list.size(); ++i)
    {
        CAPTURE (list[i].getRelease().name);
        CHECK (list[i].canDownload());
        list[i].download();
        CHECK (list[i].getState() == SoundPack::State::downloading);
    }

    for (int i = 0; i < list.size(); ++i)
    {
        CAPTURE (list[i].getRelease().name);
        REQUIRE (waitForSoundPack (list[i]));
        CHECK (list[i].getError() == juce::String());
        CHECK (list[i].getState() == SoundPack::State::installed);
    }

    CHECK (packs.folder.getChildFile ("Phazite Grand Piano/Grand Piano.sfz").existsAsFile());
    CHECK (packs.folder.getChildFile ("Stand-In Strings/Bowed.sfz").existsAsFile());

    // Without a stand-in, as the app there: it can't, and says so, and installs from the file.
    TemporaryFolder elsewhere;
    SoundPack alone (elsewhere.folder, piano.served);
    CHECK_FALSE (alone.canDownload());
    alone.download();
    REQUIRE (waitForSoundPack (alone));
    CHECK (alone.getState() == SoundPack::State::failed);
    CHECK (alone.getError()
           == juce::String (
               "Phazite needs libcurl to download, and this computer doesn't have it. Download Phazite-Grand-Piano-1.zip in a browser, "
               "and install it from the file."));
    alone.installFromFile (piano.zip);
    REQUIRE (waitForSoundPack (alone));
    CHECK (alone.getState() == SoundPack::State::installed);
}

TEST_CASE ("A pack whose address answers 404 fails plainly, and installs from its file downloaded by hand")
{
    phazite::test::PackServer server;
    phazite::test::PianoPackRelease piano;
    auto release = piano.release;
    release.zip = juce::URL ("https://github.com/august-byrne/phazite-sounds/releases/download/grand-piano-v1/Phazite-Grand-Piano-1.zip");
    TemporaryFolder packs;
    phazite::SoundPacks list (packs.folder, { phazite::test::makeRelease (piano.zip), release }, server.getOpener());
    auto& pack = list[1];

    pack.download();
    REQUIRE (waitForSoundPack (pack));
    CHECK (pack.getState() == SoundPack::State::failed);
    CHECK (
        pack.getError()
        == juce::String ("github.com answered 404 instead of sending Phazite Grand Piano. Try again later, or download it in a browser."));
    CHECK_FALSE (pack.getFolder().exists());
    CHECK (list[0].getState() == SoundPack::State::notInstalled);

    pack.installFromFile (piano.zip);
    REQUIRE (waitForSoundPack (pack));
    CHECK (pack.getState() == SoundPack::State::installed);
    CHECK (pack.getFolder().getChildFile ("Grand Piano.sfz").existsAsFile());
}

TEST_CASE ("A pack's download cancelled leaves nothing behind, and the other pack goes on")
{
    phazite::test::PackServer server;
    phazite::test::PackRelease sounds;
    phazite::test::PianoPackRelease piano;
    auto pianoRelease = piano.release;
    pianoRelease.zip = juce::URL ("https://example.com/piano.zip");
    auto soundsRelease = sounds.release;
    soundsRelease.zip = juce::URL ("https://example.com/sounds.zip");
    server.hold (pianoRelease.zip);
    server.answer (soundsRelease.zip, sounds.zip);

    TemporaryFolder packs;
    phazite::SoundPacks list (packs.folder, { soundsRelease, pianoRelease }, server.getOpener());
    list[1].download();
    REQUIRE (phazite::test::runTimersUntil ([&list] { return list[1].getProgress() > 0.0; }));
    list[0].download();
    list[1].cancel();
    REQUIRE (waitForSoundPack (list[1]));
    REQUIRE (waitForSoundPack (list[0]));
    CHECK (list[1].getState() == SoundPack::State::notInstalled);
    CHECK (list[1].getError().isEmpty());
    CHECK (list[0].getState() == SoundPack::State::installed);
    CHECK_FALSE (list[1].getFolder().exists());
    CHECK_FALSE (packs.folder.getChildFile ("Phazite Grand Piano.zip").exists());
    CHECK (packs.folder.findChildFiles (juce::File::findFiles, false).isEmpty()); // no part of the download left
}

TEST_CASE ("A pack's watch tells that its files changed once its work has ended: updated, installed again after its folder went, or "
           "removed; not for an update cancelled or a removal refused")
{
    const phazite::test::PackRelease source;
    TemporaryFolder temp;
    const auto packs = temp.folder.getChildFile ("Packs");
    phazite::test::writePack (packs.getChildFile ("Phazite Sounds"), "Phazite Sounds", 1, true);
    SoundPack pack (packs, source.release, {}, phazite::PluginInstalls::deleteInstead);
    REQUIRE (pack.hasUpdate());
    phazite::SoundPackWatch watch (pack);
    CHECK_FALSE (watch.haveFilesChanged());

    std::atomic<bool> unpacking { false };
    phazite::test::holdUnpacking (pack, unpacking);
    pack.download();
    REQUIRE (phazite::test::runTimersUntil ([&unpacking] { return unpacking.load(); }));
    CHECK_FALSE (watch.haveFilesChanged());
    pack.cancel();
    REQUIRE (waitForSoundPack (pack));
    CHECK_FALSE (watch.haveFilesChanged());
    pack.setBeforeUnpacking (nullptr);

    const auto install = [&pack]
    {
        pack.download();
        REQUIRE (waitForSoundPack (pack));
        REQUIRE (pack.getState() == SoundPack::State::installed);
    };
    install();
    CHECK (watch.haveFilesChanged());
    CHECK_FALSE (watch.haveFilesChanged()); // told once

    REQUIRE (phazite::test::runTimersUntil ([&pack] { return pack.getFolder().deleteRecursively(); }));
    install();
    CHECK (watch.haveFilesChanged());

    pack.setInUse ([] (const juce::String&) { return true; });
    pack.remove();
    REQUIRE (pack.getState() == SoundPack::State::failed);
    CHECK_FALSE (watch.haveFilesChanged());

    pack.setInUse (nullptr);
    pack.remove();
    REQUIRE (waitForSoundPack (pack));
    REQUIRE (pack.getState() == SoundPack::State::notInstalled);
    CHECK (watch.haveFilesChanged());
    CHECK_FALSE (watch.haveFilesChanged());
}

TEST_CASE ("An update and a removal wait for a file of the pack that something still reads; one that stays open stops them, and nothing "
           "changes")
{
    // An earlier version installed, and the release this Phazite installs.
    const phazite::test::PackRelease source;
    TemporaryFolder temp;
    const auto packs = temp.folder.getChildFile ("Packs");
    phazite::test::writePack (packs.getChildFile ("Phazite Sounds"), "Phazite Sounds", 1, true);
    SoundPack pack (packs, source.release, {}, phazite::PluginInstalls::deleteInstead);
    REQUIRE (pack.hasUpdate());

    // A sound of it open, as a preview, the browser's waveform or a virus scanner has one for a moment: until the pack has
    // tried to move its folder so many times (0: for as long as the test holds it). On Windows no folder moves meanwhile.
    std::unique_ptr<juce::FileInputStream> reading;
    const auto openKick = [&] (int triesUntilClosed)
    {
        pack.setBeforeMovingAgain (
            [&reading, triesUntilClosed] (int tries)
            {
                if (tries == triesUntilClosed)
                    reading = nullptr;
            });
        reading = std::make_unique<juce::FileInputStream> (pack.getFolder().getChildFile ("Drums/Kick.wav"));
        REQUIRE (reading->openedOk());
    };

    openKick (3);
    pack.download();
    REQUIRE (waitForSoundPack (pack));
    CHECK (pack.getError() == juce::String());
    CHECK (pack.getState() == SoundPack::State::installed);
    CHECK_FALSE (pack.hasUpdate());

#if JUCE_WINDOWS
    openKick (0);
    pack.remove();
    REQUIRE (waitForSoundPack (pack));
    CHECK (pack.getState() == SoundPack::State::failed);
    CHECK (pack.getError()
           == juce::String ("Phazite couldn't change Phazite Sounds. Phazite or another program has one of its files open: close the "
                            "projects that use it and any window on its folder, and try again."));
    CHECK (pack.isInstalled());
    CHECK_FALSE (pack.hasUpdate());
#endif

    openKick (3);
    pack.remove();
    REQUIRE (waitForSoundPack (pack));
    CHECK (pack.getError() == juce::String());
    CHECK (pack.getState() == SoundPack::State::notInstalled);
    CHECK_FALSE (pack.getFolder().exists());
    CHECK_FALSE (SoundPack::getWorkFolderOf (packs).exists());
}
