# The catalogue: free plug-ins and sound packs installed from inside Phazite

Part of [Phazite's design](../design.md), section 19 (plug-in hosting). The code: `src/services/Catalogue.h` (the list and
its reader), `src/services/CatalogueInstalls.h` (downloads, the unpacker, Remove and Update),
`src/player/plugins/PluginFiles.h` (the scan of what was installed), `src/services/SoundPack.h` (the sound packs' installs)
and `src/ui/browser/CataloguePage.h` (the page).

## What it is

Phazite ships a list of free plug-ins under licences its own may sit beside, and of free sound packs in the public
domain (`resources/catalogue/catalogue.json`, copied next to the app as `catalogue/catalogue.json` and installed with
it). **Get More Plug-ins and Sound Packs...** (`browser.getMore`, and the last row of the browser's Instruments and
Effects, and the gear's menu under Scan for Plug-ins) opens it in the window's card, as the settings open: the plug-ins
by category (instruments, effects, tools), then the sound packs under two headings, those of sounds and loops and those
of instruments, with a field that filters them by name, maker and what they do, and buttons over the list (**All**,
**Instruments**, **Effects**, **Tools**, **Sound Packs**) that show one part of it. **Get More Sound Packs...**, the
last row under the browser's Sounds and in each sound pack's folder there, and **More sound packs...** on the welcome
window's page of Phazite Sounds and Phazite Grand Piano, open the same page with **Sound Packs** chosen: one page, one
command, one name. Each row says what the plug-in is, who makes it, its licence (a link to its text), the size of its
download and what to know of it (JS80P needs a processor with AVX, say), and has one button whose word is the state:
**Install**, **Cancel (n%)** while it downloads, **Remove**, **Update** where another version is installed, or **Open
Its Page** for an entry Phazite doesn't install itself.

Phazite installs a plug-in only from a release its maker published on GitHub, the very file the list names, byte for byte:
the list pins each archive's address, size and SHA-256, and nothing else is accepted. Showing the page asks nothing of the
network; only Install does. Until the first install since Phazite started, the page says, over the list: "Phazite
downloads each from its maker's release on GitHub and checks that it is exactly the file listed here. All but Phazite's
own packs are other people's programs and recordings, under their own licences."

Phazite offers these programs and sounds; it doesn't ship them, and none of their code or recordings is in Phazite.
Each stays under its own licence, with its licence's text beside it where its archive has one
([third-party.md](../third-party.md), "Offered, not shipped").

## The list

Each entry: `id` (lower case letters, digits and `-`, never changed: the folder it installs into is named so), `name`,
`maker`, `kind` (`plugin`, `sounds` or `link`), `category` (`instrument`, `effect` or `tool`; a sound pack has none),
`what` (one plain sentence: what the maker says of it, or what is plain from its kind), `licence`, `licenceUrl`,
`homepage`, `version` (a link's may be left out), `note` (optional), and `archives` by platform (`windows-x64`,
`linux-x64`), each with its `url`, `size`, `sha256`, the `plugins` it holds (paths inside the zip, `/` between their
parts) and its `licenceFile` (optional). A link has no archive. A sound pack (`sounds`) has one archive, for every
platform, named `any`, which names no plug-in but its `topFolder` (the folder in the zip the pack is in; none: the zip's
top), its `licenceFile` (required, inside the top folder), its `programs` (up to 12 SFZ files the browser lists, each
inside the top folder) and its `instrumentFolders` (up to 64 folders of the programs' recordings, which the browser
never lists; no program inside one). A pack that names no programs is one of sounds and loops, every file of which the
browser lists, so it names no `instrumentFolders` either. A pack's `name` is its folder's in `Packs`: one name, as a
part of a path inside an archive is one.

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
the hosts a list in `Catalogue.cpp` to extend); its size from 1 byte to 256 MiB (a sound pack's, to 700 MiB); its
SHA-256 64 lowercase hexadecimal digits (the release's address may redirect to any HTTPS host, as GitHub's go to its storage: the size and the SHA-256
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

### The sound packs

All of them are in the public domain (CC0 1.0, by the licence file in the archive and by the maker's repository), each a
zip attached to its maker's release on GitHub. The page shows them, and the two that Phazite pins itself
(`SoundPack::getPinnedReleases()`: Phazite Sounds, which the welcome window offers, and Phazite Grand Piano, which a
preset plays), under two headings: **Sound Packs: Sounds and Loops**, those that name no programs, and **Sound Packs:
Instruments**, those that do. Each list begins with Phazite's own.

#### Phazite's own (2027-01-02)

Seventeen packs, which the [phazite-sounds](https://github.com/august-byrne/phazite-sounds) repository makes from its
recipes and releases each on its own. Each style has a pack to itself, so that nobody downloads gospel to make techno.

| Pack | What | Sounds | Zip |
|---|---|---|---|
| Phazite Basses | an electric bass played with the fingers and a plucked upright bass | 2 programs | 75 MB |
| Phazite Drum Kits | seven kits, and hand percussion | 8 programs | 362 MB |
| Phazite Guitars | eight guitars, from nylon strings to power chords | 8 programs | 119 MB |
| Phazite Cinematic | film, trailer and game music | 276 | 135 MB |
| Phazite DnB | drum and bass | 273 | 78 MB |
| Phazite Dubstep | dubstep, grime and future garage | 292 | 84 MB |
| Phazite Future | future bass | 330 | 106 MB |
| Phazite Hip-Hop | hip-hop, from boom bap and lo-fi to funk and electro | 347 | 132 MB |
| Phazite House | house, UK garage, bass house, G-house and UK bass | 406 | 143 MB |
| Phazite Latin and Afro | Latin and African dance music | 382 | 126 MB |
| Phazite Live Band | rock, metal, funk, soul, reggae, blues, swing, country and folk | 448 | 193 MB |
| Phazite Retrowave | retrowave (synthwave), vaporwave, darksynth and Italo disco | 189 | 75 MB |
| Phazite RnB | R&B, neo-soul and gospel | 421 | 161 MB |
| Phazite Techno | techno | 239 | 69 MB |
| Phazite Textures | weather, water, places, machines and foley, for any music | 156 | 93 MB |
| Phazite Trance | trance, goa and psytrance | 307 | 124 MB |
| Phazite Trap | trap, drill, phonk, plugg and rage | 284 | 91 MB |

A new version of one is a new release there, and a new pin here: its entry's `version`, its archive's `url`, `size` and
`sha256`, and the numbers in its `what`. The list and its zips can be checked before a release is public
(`PHAZITE_CATALOGUE_ZIPS`, `tests/CatalogueOnlineTests.cpp`); the list goes out once it is, as its downloads answer 404
until then.

#### Other makers' (2026-12-08)

Seven packs, each measured as Phazite's Sampler loads it before it was listed (below):

| Pack | Maker | What | Programs listed | Zip |
|---|---|---|---|---|
| Upright Piano KW | FreePats | piano | 1 | 31 MB |
| Spanish Classical Guitar | FreePats | nylon-string guitar | 1 | 4.7 MB |
| Emilyguitar | Karoryfer Samples | electric guitar | 4 of 6 | 99 MB |
| Growlybass | Karoryfer Samples | electric bass | 7 | 160 MB |
| D. Smolken Double Bass | D. Smolken | double bass, bowed and plucked | 2 of 3 | 253 MB |
| String Cyborgs | Karoryfer Samples | bowed cello and double bass as a synth's oscillators | 2 of 34 | 61 MB |
| Ganjo | itsclipping | six-string guitar banjo | 1 | 23 MB |

A program is listed only where it plays right as Phazite loads it: every region loads, none is left out (a key switch, a
release or controller trigger the Sampler doesn't read yet leaves one out), no file is missing, and nothing it leaves
unread changes which recording a key plays or its pitch, it plays the keys it is listed for, and every recording it
plays is in one of its entry's `instrumentFolders`. `tests/CatalogueOnlineTests.cpp` judges each listed program so as it
measures it ("Every SFZ instrument in a folder, measured as Phazite loads it"): the opcodes that change what plays, each
with its reason, are its `changesWhatPlays`, and the keys each program is listed for its `listedKeys`, each kept in that
one place. What a listed program leaves unread changes only its tone or its feel: `amp_velcurve`, `amp_random`, `bend`,
`offset_random`, `cutoff`, `fil_type` and `width`. A pack's entry says in its `note` what of it isn't listed and why. Of
a pack of sounds the same tests open every sound and every MIDI file, and compare how many sounds it holds with the
number its `what` begins with.

#### Not in the list, and why

| Pack | Maker | Why |
|---|---|---|
| Bear Sax (wind) | Karoryfer Samples | Its solo and duo programs leave out key-switched and triggered regions; its one program that plays whole, a percussion of key noises, leaves `pitch` unread, which changes its pitch. No wind pack plays right. |
| Big Rusty Drums | Karoryfer Samples | Its kits leave out the regions played by controllers and generated ones; its programs in `Programs/` fail to load (they include files by relative paths the Sampler doesn't follow); the one that plays whole is a set of noises, no kit. Its zip (619 MB, 4,871 files) fits the limits. No drum pack tried plays right (Phazite Drum Kits, made for the Sampler, does). |
| Bigcat Cello | Karoryfer Samples | All three programs leave out release triggers and controller regions. |
| Osiris Piano | Versilian Studios and Karoryfer Samples | Both programs leave out about 2,500 controller regions each. |

What the Sampler would need to read for these (key switches, release triggers, regions on controllers, `#include` of
relative paths, `pitch`) is open work in [the backlog](../backlog.md).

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

The recycle bin is Windows' own (JUCE's `moveToTrash()` asks it with no warning wanted): where the bin has no room for
a folder, or its drive has no bin, Windows deletes it for good, asks nothing and still says it went. Phazite deletes
nothing there itself, and promises no more than that. What goes there is almost always Phazite's own download, an
installed copy of a plug-in's or a sound pack's release anyone can download again. The one exception is a folder of the
user's own in `Packs/<name>` without Phazite's record of it (copied in, or left by an earlier build), which goes to the
bin as that pack is installed in its place: where the bin can't hold it, Windows deletes it for good like any other.

## A sound pack's install

Every sound pack installs the same way (`SoundPack`, one for each pack in `SoundPacks`: Phazite Sounds, Phazite Grand
Piano, then the list's in its order), each on a thread of its own, several at once:

1. Its zip downloads into the packs' work folder, `Documents/Phazite/Packs (work)`, beside the packs' folder on the same
   volume, which the library leaves out of every listing, walk and search, whichever of its folders reaches it; its
   size and SHA-256 must be the list's, as a plug-in's must. A zip downloaded in a browser installs from the file the
   same way (**Install from a File...**, beside **Open Its Page** once an install
   failed), if it is that zip byte for byte.
2. The unpacker that trusts nothing (above) unpacks it into `Packs (work)/<name> (installing)`, with a sound pack's
   limits: 20,000 files and 2 GiB written (the list's largest pack tried, Big Rusty Drums, holds 4,871 files and 731 MB;
   Phazite Grand Piano 230). From a sound pack it takes every file under its top folder, at its path from there; nothing
   above it. Its licence's text and its programs must be there, and its top folder must hold a file, or nothing is
   installed; an entry that would be written as `installed.json` refuses it.
3. Phazite writes its own record there, `installed.json`: the pack's id, version and zip's SHA-256, and its programs,
   instruments' folders and licence's text as paths in the pack's folder. Then the folder moves to `Packs/<name>`, in
   place of what was there (an update): all of it or none.

The record alone says that a pack is installed, and of which zip, and which of its files the browser lists: nothing the
pack holds is trusted to say it (a maker's own `sources.json` is a file like any other). A pack whose record names
another zip than the list's offers **Update**. **Cancel** stops a download or an install (Phazite quitting stops one
the same way, at once, leaving nothing half unpacked), on the welcome window's row, the page's row (**Cancel
(Installing...)** while it unpacks) and the card that offers a preset's pack alike; once the new files go in place, it
finishes. A pack the open project plays (a sampler of its song names one of its programs, `pack:<name>/...`, whether its
recordings are read whole or from disk) isn't removed: Remove says "Phazite didn't remove ...: the open project plays it.
Close the project, or take the pack's instruments out of it, and try again." and changes nothing. Otherwise **Remove**
moves the pack's folder aside into the work folder, then to the recycle bin (or back where it was, said, if the bin
won't take it); a pack whose recordings another project or program holds open (on Windows) is said to be in use, and
nothing changes, as for a plug-in. **Update** moves the version before aside into the work folder, puts the new one in
its place, then sends the old to the recycle bin; if the bin won't take it, it stays whole in the work folder (Phazite
deletes none of it itself), and the row says where: "... is installed, but the files of the version before couldn't go
to the recycle bin: they are in ...". A `Packs/<name>` that is a link to another place is never followed. What a run
stopped by force leaves in the packs' work folder (an unpacking, a download, a version set aside) is thrown away on a
thread of its own as Phazite starts, as the plug-ins' is: a version set aside goes to the recycle bin, or stays whole.
The work folder goes once no install or removal uses it.

In the browser an installed pack is a folder under Sounds, named after it. A pack of sounds shows its folders and every
sound and MIDI file in them, which search finds. Of a pack of instruments, its programs are instruments, under
Instruments and in search; its instruments' folders are never listed, indexed or found, and its SFZ files that aren't
programs are neither instruments nor found by search, though its folder lists them, as files ([browser.md](browser.md),
"Sound packs"). A folder in the packs' folder that holds Phazite's record is a pack, whether or not the list still names
it. A song names a program by the pack's form, `pack:<pack's name>/<path>.sfz`, so that it plays wherever the packs'
folder is, and the Project view offers the download of a pack a song needs that isn't installed, as a preset that needs
one offers it.

## Where they go, and the scan

`Documents/Phazite/Plug-ins` is one of the folders **Scan for Plug-ins** looks in: it is added to the scan's folders each
time the scan opens, so that removing it there by accident doesn't hide the plug-ins installed here, and the page's foot
names it. A plug-in installed from the page is scanned at once and needs no scan by hand.

## Planned

- More hosts than GitHub's releases, each added to the reader's list with the form of its addresses.
- On Linux, the archives that come as `.tar.xz` or `.tgz`, once Phazite reads them with the same care.

## Declined

- Trusting a pack's own files to say what it is (a `sources.json`, or a bank of a player's own): Phazite's record says it.
- Running a maker's installer: Phazite unpacks files it can judge; an installer can do anything.
- Asking the network as the page opens (for newer versions, say): the list ships with Phazite, and a newer Phazite
  brings a newer list.
