// SPDX-License-Identifier: AGPL-3.0-or-later
// The catalogue's plug-ins installed from inside Phazite (docs/design/catalogue.md), one at a time, on a thread of its own:
// an entry's archive downloaded only when the user asks, into a .part file in the work folder (Documents/Phazite/Plug-ins
// (work), beside Phazite's own folder for them, Documents/Phazite/Plug-ins, on the same volume, where no scan looks),
// checked to be the archive the catalogue pins, byte for byte (its size and SHA-256), and unpacked there by a reader that
// trusts nothing in it: only the plug-ins the entry lists and its licence's text are written, then moved to Plug-ins/<id>/,
// all of it or none, beside an installed.json that alone says what is installed. Nothing outside Phazite's folders is
// written, and no installer is run: Phazite's plug-in scan then takes the new plug-ins in, in a helper, as any plug-in found
// in a scanned folder (player/plugins/PluginFiles.h). Remove moves the folder aside into the work folder, the scan forgets
// its plug-ins, and it goes to the recycle bin, or stays there whole, said; an Update installs the new version, then
// removes the old, in one action. A Plug-ins/<id> that is a link to another place is never followed: Remove and Update
// refuse it. What a run stopped by force left in the work folder is thrown away off the message thread: as this starts,
// and before each job.
#pragma once

#include "Catalogue.h"
#include "Download.h"
#include "player/engine/EngineContext.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
//==============================================================================
// The unpacker, which trusts nothing in a zip: every entry's name, with '\' read as a separator, walked from where it is
// unpacked (walkPathWithin()) and refused if it climbs out, is absolute, holds a ':' or a control character, names a device
// or has a part that ends in a dot or a space; an entry that is a link (a symbolic link, as juce::ZipFile reads it from the
// entry's attributes) refused, as are two entries of one name (any case, as Windows folds it), more than maxEntries
// entries, and more than maxBytes written in all, counted as it writes (an entry that holds more than it says stops there,
// refused). From a plug-in's archive, only the entries under its listed plug-ins and its licence file are written: each
// plug-in as the last part of its path, the licence as its own name, directly in the folder. From a sound pack's (one that
// lists no plug-in), every file under its top folder, at its path from there (the zip's top where it names none). A listed
// plug-in, program or licence the zip doesn't hold refuses it, as does a top folder with no file in it; and an entry
// that would be written as the folder's installed.json, which says what is installed. What it wrote stays where it
// failed: its caller unpacks into a folder of its own, which it deletes.
struct UnpackLimits
{
    int maxEntries = 20000;
    juce::int64 maxBytes = juce::int64 { 1 } << 30;

    // A sound pack's: 20,000 files and 2 GiB unpacked (the catalogue's largest, 4,871 files and 731 MB; Phazite Grand
    // Piano, 230 files).
    static UnpackLimits forPacks() noexcept { return { .maxEntries = 20000, .maxBytes = juce::int64 { 2 } << 30 }; }
};

// What the archive's names say before anything is written: the same refusals, but of the bytes. Nothing is written.
juce::Result checkArchive (juce::ZipFile&, const CatalogueArchive&, UnpackLimits = {});
juce::Result unpackArchive (juce::ZipFile&, const CatalogueArchive&, const juce::File& into, const std::function<bool()>& shouldStop = {},
                            UnpackLimits = {});

// Whether the file is a link to another place: a junction or a symbolic link. On Windows by its reparse point's tag, as
// juce::File::isSymbolicLink() says so of every reparse point, a cloud file's placeholder too (a folder that OneDrive
// keeps, say), which is the folder itself; elsewhere juce::File::isSymbolicLink(). JUCE workaround W70
// (docs/juce-workarounds.md).
bool isLinkElsewhere (const juce::File&);

// Whether a program holds one of the folder's files open, which a removal would leave behind: on Windows, a recording a
// project plays, a plug-in a helper has loaded, a virus scanner or a window on the folder (each file opened to write;
// nothing written; links inside never followed). Elsewhere none is. False once shouldStop says so.
bool holdsFileOpen (const juce::File& folder, const std::function<bool()>& shouldStop = {});

//==============================================================================
class PluginInstalls : public juce::ChangeBroadcaster
{
public:
    // Documents/Phazite/Plug-ins.
    static juce::File getDefaultFolder();

    // What throws a folder away: to the recycle bin (juce::File::moveToTrash()), whole or not at all. Whether it went.
    using Discard = std::function<bool (const juce::File&)>;

    // For tests, which leave the user's bin alone: deletes it.
    static bool deleteInstead (const juce::File&);

    // Called on the job's thread at points of an install, for tests that act there: once the download has arrived, checked,
    // before it is unpacked; once it is unpacked, whole, before it is put in place; and before the new plug-ins are scanned.
    struct Hooks
    {
        std::function<void()> downloaded {}, unpacked {}, scanning {};
    };

    // What can be installed (the catalogue), where, for which platform, and the engine whose plug-in list the installed
    // plug-ins join (none: they join none, as in tests of the installing alone), which outlives this; where it works (the
    // download's .part, the unpacking, what is set aside), a folder beside it on the same volume that no scan looks in and
    // that holds nothing but Phazite's work, whose leftovers it throws away (none: "<folder's name> (work)" beside it; one
    // that is a link to another place is tidied of nothing); what throws away what is removed (none: the recycle bin); and what
    // answers at an address (none: the network, Download::openWeb(); tests give stand-ins for servers).
    struct Options
    {
        juce::File folder = getDefaultFolder();
        Catalogue catalogue {};
        juce::String platform = getThisPlatform();
        EngineContext* engine = nullptr;
        juce::File workFolder {};
        Discard discard {};
        Download::Opener open {};
        Hooks hooks {};
    };

    explicit PluginInstalls (Options);
    ~PluginInstalls() override;

    const Catalogue& getCatalogue() const noexcept { return catalogue; }
    const juce::File& getFolder() const noexcept { return folder; }
    const juce::File& getWorkFolder() const noexcept { return workFolder; }
    const juce::String& getPlatform() const noexcept { return platform; }
    juce::File getFolderOf (const juce::String& id) const { return folder.getChildFile (id); }

    // What its installed.json says is installed in Plug-ins/<id>: the entry's id, version and archive's SHA-256, and its
    // plug-ins' names in that folder. Read as it starts and after each install or removal.
    struct Installed
    {
        juce::String id {}, version {}, sha256 {};
        juce::StringArray plugins {};
    };

    std::optional<Installed> findInstalled (const juce::String& id) const;
    std::vector<Installed> getInstalled() const;

    // Reads an installed.json with the catalogue's care (Catalogue.h): its id must be its folder's, each plug-in a name in it.
    static std::optional<Installed> readInstalled (const juce::File& folder);

    // What the one install or removal under way does, and how the last one ended. A change message follows each change of
    // these (and of what is installed).
    enum class Work
    {
        none,
        downloading,
        installing, // unpacking, putting in place, and the scan
        removing
    };

    Work getWork() const;
    juce::String getWorkId() const; // the entry it is for, or the last one's
    double getProgress() const;     // of a download, from 0 to 1
    juce::String getError() const;  // the last one's, if it failed; empty otherwise
    juce::String getErrorId() const;

    // Whether an install has begun since Phazite started.
    bool hasInstalledThisSession() const;

    // Installs the entry's archive for this platform (an update where another version is installed), or removes what is
    // installed of an entry, on a thread of its own. Does nothing while another is under way, nor for an entry this can't
    // install (a link, a sound pack, one without an archive here).
    bool canInstall (const CatalogueEntry&) const;
    void install (const CatalogueEntry&);
    void remove (const juce::String& id);

    // Stops a download: nothing is installed, and nothing is wrong. Once the unpacking has begun, the install runs to its end.
    void cancel();

private:
    struct Job;
    struct Tidy;

    const juce::File folder, workFolder;
    const Catalogue catalogue;
    const juce::String platform;
    EngineContext* const engine;
    const Discard discard;
    const Download::Opener open;
    const Hooks hooks;
    std::unique_ptr<Tidy> tidy; // the start's, which each job waits for
    std::unique_ptr<Job> job;

    mutable juce::CriticalSection lock; // guards what follows, which the job's thread changes
    Work work = Work::none;
    juce::String workId, error, errorId;
    double progress = 0.0;
    bool installedThisSession = false;
    std::vector<Installed> installed;

    void start (Work, const CatalogueEntry&);
    void update (Work, double newProgress);
    void finish (const juce::Result&);
    void readAllInstalled();

    // On the job's thread: the archive, checked, unpacked and put in place, replacing what was installed (what the user
    // should know though it was installed, in note: where the version before's files stayed); and an entry's folder
    // removed. Then the plug-ins' scan.
    juce::Result place (const CatalogueEntry&, const CatalogueArchive&, const juce::File& zip, const std::function<bool()>& shouldStop,
                        juce::String& note);
    juce::Result removeFolder (const juce::String& id, const juce::String& name, const std::function<bool()>& shouldStop);

    // Thrown away by the options' discard (a link alone, never what it leads to): whether it went. The recycle bin is
    // Windows': where the bin has no room for it, or its drive has no bin, Windows deletes it for good and still says it went
    // (these are Phazite's own downloads, which anyone can download again: nothing of the user's is lost).
    bool throwAway (const juce::File& old) const;

    // What a run stopped by force left in the work folder thrown away: an unpacking, a download, a copy set aside (to the
    // recycle bin, or left whole). Never on the message thread.
    void tidyWork() const;
};
} // namespace phazite
