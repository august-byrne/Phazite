# The catalogue: free plug-ins installed from inside Phazite

Part of [Phazite's design](../design.md), section 19 (plug-in hosting). The code: `src/services/Catalogue.h` (the list and
its reader), `src/services/CatalogueInstalls.h` (downloads, the unpacker, Remove and Update),
`src/model/plugins/PluginFiles.h` (the scan of what was installed) and `src/ui/browser/CataloguePage.h` (the page).

## What it is

Phazite ships a list of free plug-ins under licences its own may sit beside (`resources/catalogue/catalogue.json`, copied
next to the app as `catalogue/catalogue.json` and installed with it). **Get More Plug-ins...** (`browser.getMore`, and
the last row of the browser's Instruments and Effects, and the gear's menu under Scan for Plug-ins) opens it in the window's card, as the settings open: the plug-ins
by category (instruments, effects, tools), with a field that filters them by name, maker and what they do. Each row
says what the plug-in is, who makes it, its licence (a link to its text), the size of its download and what to know of
it (JS80P needs a processor with AVX, say), and has one button whose word is the state: **Install**, **Cancel (n%)**
while it downloads, **Remove**, **Update** where another version is installed, or **Open Its Page** for an entry Phazite
doesn't install itself.

Phazite installs a plug-in only from a release its maker published on GitHub, the very file the list names, byte for byte:
the list pins each archive's address, size and SHA-256, and nothing else is accepted. Showing the page asks nothing of the
network; only Install does. Until the first install since Phazite started, the page says, over the list: "Phazite
downloads each from its maker's release on GitHub and checks that it is exactly the file listed here; these are other
people's programs under their own licences."

Phazite offers these programs; it doesn't ship them, and none of their code is in Phazite. Each stays under its own
licence, with its licence's text beside it where its archive has one ([third-party.md](../third-party.md), "Offered, not
shipped").

## The list

Each entry: `id` (lower case letters, digits and `-`, never changed: the folder it installs into is named so), `name`,
`maker`, `kind` (`plugin`, `sounds` or `link`), `category` (`instrument`, `effect` or `tool`), `what` (one plain
sentence: what the maker says of it, or what is plain from its kind), `licence`, `licenceUrl`, `homepage`, `version` (a
link's may be left out), `note` (optional), and `archives` by platform (`windows-x64`, `linux-x64`), each with its `url`, `size`,
`sha256`, the `plugins` it holds (paths inside the zip, `/` between their parts) and its `licenceFile` (optional). A
link has no archive. A sound pack's archive (`sounds`) names no plug-in; the reader knows the kind, and its installs are
a later step.

`licence` is the licence's name as the maker's repository states it, in SPDX's short form: `GPL-3.0`, `GPL-2.0`,
`AGPL-3.0`, `MIT`, `BSD-3-Clause`... A plain form asserts neither `-only` nor `-or-later`: it names the licence in the
form the repository states it, and no more. `-or-later` is written only where the maker's own words say "or any later
version" of its code (AIDA-X's README does); `-only` only where the maker writes that. The licence's text is behind `licenceUrl`, the licence file in the maker's
repository; what the field can't say (parts of a plug-in under another licence) goes in `note`. For a new entry: the
licence file at the root of its repository names the licence; read the README for "or (at your option) any later
version" before writing `-or-later`. `homepage` is the project's repository on GitHub, and `licenceUrl` its licence file
there, where anyone can check them.

The reader reads the file as anyone's file is read: 1 MiB at most, 1,000 entries, texts of 2,000 bytes; an id of its
form, once; an archive's address HTTPS on github.com, a release's asset (`/<owner>/<repo>/releases/download/<tag>/<file>`,
the hosts a list in `Catalogue.cpp` to extend); its size from 1 byte to 256 MiB; its SHA-256 64 lowercase hexadecimal
digits (the release's address may redirect to any HTTPS host, as GitHub's go to its storage: the size and the SHA-256
are what make the file the one listed); each path inside it relative, without a step out, a device's name, a `\` or a `:`, ending in `.vst3`, each of a
last name of its own; a field or a platform it doesn't know leaves the entry out. An entry that breaks a rule is left
out, and counted: the page's foot says how many. `tests/CatalogueTests.cpp` reads the shipped file whole, with nothing
left out, and holds the licences to the list Phazite's may sit beside.

### The first list (2026-12-07)

Installed by Phazite (Windows; on Linux where the maker's release has a zip of the VST3): Dexed, Six Sines, JS80P (its
build for processors with AVX, as one file), RipplerX, JC303, INTERSECT, Dragonfly Reverb (four
reverbs; Windows), CloudReverb, REEV-R (one impulse response comes with it), master_me (Windows), Zam Plugins (19
effects; Windows), gate12, time12 (Windows), filtr (Windows), Fire, PeakEater (Windows), Wolf Shaper and AIDA-X
(Windows). Linked to their makers' pages, whose installers install them: sfizz, ZL Equalizer 2, Surge XT, Geonkick,
Odin 2, Wavetable, ChowTapeModel, Neural Amp Modeler, NeuralNote, plugdata and Cardinal.
That is 18 installed and 11 linked.

Left out on purpose: Stochas (a sequencer that sends notes to the instrument after it, which Phazite doesn't take from a
plug-in yet: it returns with MIDI out of plug-ins), OB-Xf (its patches come only with its installer), K-Meter (it needs a folder beside it and a
runtime), ysfx (a pre-release) and Airwindows Consolidated (its address is replaced at every build, so no SHA-256 can
pin it). On Linux, those whose releases are a `.tar.xz` or `.tgz`, or have no hashed zip, have no download there for now:
their rows open their pages.

## An install

One at a time, on a thread of its own, never ended by force; Cancel stops a download.

1. The archive downloads into a `.part` file in the work folder, `Documents/Phazite/Plug-ins (work)`, beside Phazite's
   own folder for plug-ins on the same volume and never scanned, never more bytes than its size (`services/Download.h`: HTTPS only, redirects to HTTPS only, a generic User-Agent).
2. Its size and SHA-256 must be the list's, or nothing is installed: "The download stopped before it finished", "The
   download was damaged", or what the server answered.
3. The unpacker (`unpackArchive()`) trusts nothing in the zip. It judges every entry's name first, `\` read as a
   separator, and refuses the whole archive for a name that climbs out, is absolute, names a drive or a stream, holds a
   control character, names a device or has a part ending in a dot or a space; for a link (a symbolic link, as
   `juce::ZipFile` reads it from the entry's attributes); for two files of one name, in any case; for more than 20,000
   entries; and for more than 1 GiB to write, as the archive says, then as it writes (an entry that holds more than it says
   stops there). It writes only the listed plug-ins (each by the last part of its path) and the licence's text, nothing
   else the zip holds (a program, an installer, other formats), each file new, within the folder; a listed plug-in or
   licence the zip doesn't hold refuses it. Phazite writes the files itself rather than through
   `juce::ZipFile::uncompressEntry()`, which would make the links it is given.
4. It unpacks into `Plug-ins (work)/<id> (installing)`, writes `installed.json` there (the id, the version, the
   archive's SHA-256 and the plug-ins' names), then moves the folder to `Plug-ins/<id>`: all of it, or none. A scan while
   it unpacks finds nothing of it. `installed.json`, read
   with the list's care, alone says what is installed.
5. The plug-ins are scanned as any plug-in is, in a helper (`PluginFileScan`), and join the plug-ins Phazite knows: the
   device list and the browser offer them at once.

Phazite runs no installer, and nothing from the archive runs in Phazite's own process: a plug-in's code is loaded only
in Phazite's helper, as every plug-in's is. Nothing outside Phazite's folders is written. A stop that comes once the
download has arrived is a cancel too: nothing is installed, and the row says nothing went wrong.

**Remove** moves `Plug-ins/<id>` aside whole, into the work folder, the scan forgets its plug-ins, and the folder goes to
the recycle bin. If the bin won't take it, it stays whole in the work folder, which no scan looks in, and the row says
where: "... is removed, but its files couldn't go to the recycle bin: they are in ...". On Windows a plug-in a
helper has loaded can't be deleted or changed, though Windows still lets its folder move (and go to the recycle bin), so
Phazite first opens each of its files to write, which a loaded one refuses (nothing is written): if one is held, nothing
moves and the row says "Phazite or another program has one of its files open: close the projects that use it and any
window on its folder, and try again." (a virus scanner or a window on the folder gives the same answer). Each of its
files is looked at in the entry's own folder alone: a junction or a symbolic link inside it is never followed, and a
quit during the look moves nothing. (On Linux a loaded
plug-in's files can go, and its helper keeps playing what it loaded until the project closes.) A `Plug-ins/<id>` that
is a link to another place (a junction or a symbolic link another program made) is refused by Remove and Update, which
follow nothing and move nothing. A link is told by its reparse point's tag on Windows, so that a folder OneDrive keeps (a
reparse point of its own kind, where Documents is backed up by OneDrive, as Windows 11 sets it up) is a folder like any
other. **Update** installs the new version beside the old, then puts the old aside the same
way and removes it, in one action; an update that fails leaves the version before as it was.

What a run stopped by force leaves in the work folder (an unpacking, a download, a copy set aside) is thrown away on a
thread of its own as Phazite starts, and by the job's thread before each install or removal, never by the message
thread; a copy set aside goes to the recycle bin, or stays whole. A work folder that is itself a link to another place
is tidied of nothing.

The recycle bin is Windows' own: where the bin has no room for a folder, or its drive has no bin, Windows deletes it
for good and still says it went. What goes there is Phazite's own download, an installed copy of a release anyone can
download again, so nothing of the user's is lost.

## Where they go, and the scan

`Documents/Phazite/Plug-ins` is one of the folders **Scan for Plug-ins** looks in: it is added to the scan's folders each
time the scan opens, so that removing it there by accident doesn't hide the plug-ins installed here, and the page's foot
names it. A plug-in installed from the page is scanned at once and needs no scan by hand.

## Planned

- Sound packs from the list (`kind: sounds`): the reader knows them; installing them is a later step of the roadmap.
- More hosts than GitHub's releases, each added to the reader's list with the form of its addresses.
- On Linux, the archives that come as `.tar.xz` or `.tgz`, once Phazite reads them with the same care.

## Declined

- Running a maker's installer: Phazite unpacks files it can judge; an installer can do anything.
- Asking the network as the page opens (for newer versions, say): the list ships with Phazite, and a newer Phazite
  brings a newer list.
