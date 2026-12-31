# The project format

*How a Phazite project is kept on disk, for anyone writing a tool that reads or writes one: its folder, its `.phazite`
file and what the song in it holds. Written 2026-11-09, from the [format audit](archive/format-audit.md). The song's elements and
properties are described one by one, with their types and ranges, in
[`src/model/base/internal/Schema.h`](../src/model/base/internal/Schema.h), the one place Phazite names them; the
history beside the project is [versions-format.md](versions-format.md). Where this file and the code disagree, the code is
right and this file has a bug.*

This text is under the AGPL, as all of Phazite is. Implementing the format it describes, in software of any license, open
or closed, needs no permission: copyright covers the text, not the format.

Phazite is pre-alpha, and the format has no version yet: an update may change it, until the owner says compatibility
starts ([design.md, section 18](design.md#18-projects-saving-and-export)).

## 1. The folder

```
<name>/
  <name>.phazite   the song (section 2)
  Audio/           recordings and imported audio, copied in as they come: written once, never changed
  Generated/       sounds Phazite made
  Renders/         exports; and once the song was shared by a link Shared song.id, 32 hexadecimal digits made at random,
                   by which the computer that shared it finds the song's links (the project holds none)
  Backups/         earlier saves of the project file, kept by age, and the autosave; while it is open, also what its
                   takes write down for a crash (Phazite's own, of no fixed form)
  Cache/           what Phazite can make again: frozen tracks, stretched clips' renders; safe to delete
  Versions/        the project's history (versions-format.md)
```

The song names its files by paths relative to the project's folder, with `/` between their parts. A file the song
couldn't copy in keeps its full path, but for one under the user's home folder, which is written from there as `~/` and
the rest, with `/` between its parts, so that the file names no user (`~/Music/Kick.wav`, read as that path in the home
folder of whoever opens it); a file elsewhere keeps its full path as it is (`D:\Samples\Kick.wav`). A plug-in's
`identifier`, its file on the computer it was added on, is written the same way
(`~/AppData/Local/Programs/Common/VST3/Synth.vst3`, `C:\Program Files\Common Files\VST3\Synth.vst3`). A project is
portable as its folder: copy or zip the folder.

## 2. The file

The `.phazite` file is the song alone, as UTF-8 XML, with lines ending in a line feed:
- `<?xml version="1.0" encoding="UTF-8"?>`, an empty line, then the song's element, `PHAZITE`;
- each element on a line of its own, indented two spaces a level;
- each property on a line of its own, in the order of their names (byte order of their UTF-8), the first beside the
  element's type and the others under it, so that a tool that compares text (git, say) shows a change as the lines it
  changed;
- `/>` for an element with no children.

Values are written as the versions' pieces write them ([versions-format.md, section 4](versions-format.md#4-pieces)):
whole numbers in their digits without `.0`, a float's value in the fewest digits that read back as that float, other
numbers in 15 significant digits, true and false as `1` and `0`, text without the characters XML 1.0 can't hold, and `&`
`<` `>` `"` tab, line feed and carriage return escaped. Every other character is written as it is, in UTF-8.

A reader must take any XML 1.0 (other writers may indent differently). Phazite reads the file with a reader of its own
([`src/model/base/internal/XmlReader.h`](../src/model/base/internal/XmlReader.h)): XML 1.0's elements and attributes, the
five named entities and character references, the declaration, comments and processing instructions skipped, text and
CDATA between tags dropped, a document type declaration skipped with nothing in it expanded; UTF-8 (a byte-order mark
skipped), or UTF-16 with its byte-order mark. It takes what Phazite always opened, though XML doesn't: a name of any
letters, digits, `_`, `:`, `.`, `-` and characters past ASCII; `<` in a value; a tab or a line end in a value as it is (it
is written back escaped); and NUL bytes after the song's element (what a power cut can leave at a file's end). A byte that
isn't part of UTF-8, and a character reference to what is no character (`&#0;`, a surrogate, past U+10FFFF, or more
digits than any character has), are read as U+FFFD; a reference may have any count of leading zeros; of an attribute
given twice the first holds; a document type's comments and processing instructions are passed over whatever quotes they
hold. Everything else that isn't well-formed XML is refused, each kind with its reason and its line:
- a file that ends before what it began is closed, even inside its last end tag: a file cut short is damaged (Phazite
  writes a file whole or not at all, and its backups, its autosave and its History are there for it);
- a malformed tag: a value without its quotes, white space after `<`, a name missing, an attribute without `=`;
- an end tag that closes another element than the one open;
- an entity other than the five (`&AMP;` among them, and a document type's own, which nothing expands);
- a character reference without its digits or its `;`;
- anything after the song's element but white space, comments, processing instructions and NUL bytes;
- no element at all;
- an element at a 257th level, with an end tag of its own or none (`<A/>`): the loader's passes and the readers walk a
  song level by level;
- an element with more than 65,535 attributes as written (one given twice counted twice);
- a file larger than 2 GB (2^31 − 1 bytes), as it is or once its bytes that aren't UTF-8 are made U+FFFD (three bytes
  each) or its UTF-16 made UTF-8: the largest text whose every length and index the reader can hold;
- a file the computer hasn't the memory to read now.

Phazite keeps nothing it doesn't know: the song
holds what this page names, as values in Phazite's own types, so a property or an element it doesn't know, anywhere in
the file, goes as the song opens, with all it holds, and so does text between tags. Phazite writes a clip's properties
only while they are set, so one another program wrote at its default (`offset="0"`, `name=""`) is gone at the next
save. An element it does know, where `Schema.h` doesn't put it, it leaves out as it opens the file (section 7).

## 3. The song

`PHAZITE` holds, among others (Schema.h names every one), its children written in one order, the order Schema.h describes
them in (`LASTKEY`, `TEMPOMAP`, `PIANOROLL`, `TRACKS`, `MASTER`, `AUTOMATION`, `MIDILINKS`, `MERGING`, `SECTIONS`,
`CHORDLANE`), each where the song holds it: a file whose children came in another order is read as well, and written in
this one at its first save:
- `TEMPOMAP`: the tempos (`TEMPO`: `beat`, `bpm`, and `curve`, written only while it isn't 1, a step) and time
  signatures (`TIMESIGNATURE`: `beat`, `numerator`, `denominator`), each from its beat. Read in any order, each kind
  by beat, one of a kind for a beat (a tempo's or a time signature's key is its beat: of two at one beat the first
  stays, as "References" below says); a number that is absent or none reads as its description says (a `bpm` of 120, a
  `numerator` and a `denominator` of 4, a `beat` of 0, a `curve` of 1), a kind with none holds one from the song's
  start, and a property or an element Phazite doesn't know on the map or an entry isn't kept. Phazite writes the tempos
  first, then the time signatures, each kind by beat;
- `TRACKS`: the tracks top to bottom, a folder's tracks inside it, each with its clips (first among its elements, in
  the track's order of them), its devices, its sends and its channel, and, on a track's or a bus's `TRACK`, its
  `output`: the ID of the track or the bus its sound plays into, none for where it is (the nearest bus it is in, or
  else the master), or `0` for one that plays nowhere of its own and is heard only through its sends; a `kind` is
  `track` or `folder`, and what a track does (it plays an instrument, records audio, takes in what others send to it)
  follows from what it holds and what names it, never from its kind; and `MASTER`, the master's channel and devices;
- `AUTOMATION`: the curves, each a parameter's by its owner's ID as `device` (a device's, a container's chain's, a
  channel's fader's or VCA's, a send's, a modulator's or a macro's: a curve stays while its owner is in the song) and
  the parameter's ID, with its points in beats,
  each at a position along the parameter's control's travel (`value`, 0 to 1, as its knob or fader moves along its
  scale: for a frequency, logarithmic, minimum × (maximum / minimum)^position, so 0.5 on a 20 Hz to 20 kHz cutoff is
  632 Hz; for another skewed parameter, skewed so that its midpoint is at 0.5), so that a straight line between two
  points is an even turn of the knob; a plug-in's parameters are from 0 to 1 already, and a pan's centre is 0.5; one
  curve of a parameter, the first with a point kept as the song opens, and a property or an element Phazite doesn't know
  on `AUTOMATION`, a curve or a point isn't kept. Written in the order the song made the curves (a curve made goes after
  the others), each point's `beat` and `value`, and its `curve` only while it isn't 0; the element is written only while
  the song has a curve (a song whose last curve went is written without one);
- `MIDILINKS`: the MIDI links (MIDI learn), each a `MIDILINK` with a hardware controller, by its `channel` (1 to 16)
  and `number` (0 to 119; a link with another goes as the song opens), and the parameter it turns, by its `device`'s ID
  and its `parameter`'s ID as a curve names them (a modulator's parameter by its name; a macro by its ID as `device` and
  the word `value` as `parameter`, so that the link names the macro's ID once); one link of a controller and one of a
  parameter, the first kept as the song opens (one to a parameter the song hasn't isn't); a `channel` or a `number`
  written as text reads as the loader reads a number, made whole, and a property or an element Phazite doesn't know on
  `MIDILINKS` or a link isn't kept. Written in the song's order (a link made goes after the others), each link's four properties, its `device`'s ID as text; the
  element is written only while the song has a link, and an empty one is read as none;
- `SECTIONS`: the song's parts (`SECTION`: `id`, `start`, `length`, `name` and `energy`, always written, and `role`, `tip`
  and `colour` each written only where the section has one; a `colour` is one of the track palette's words (section 3), and one
  that is none of them goes as the song opens, the section taking its role's colour). Read in any order (the
  sections' readers sort them by their starts, two at one start in the file's order), each ID once (a second section of
  one ID, and one without an ID the song can count on from, is kept and given a new ID as the song opens, as a track or
  a clip would be: section 7, "IDs"); a number that is absent or none reads as its description says (a `start` of 0, a
  `length` of 4, an `energy` of 0.5), a number written as text reads as the loader reads a number, and a property or an
  element Phazite doesn't know on `SECTIONS` or a section isn't kept. Written in the song's order (a section made goes
  after the others); the element is written only while the song has a section, and an empty one is read as none;
- `CHORDLANE`, once the song has a chord lane (without one, its keys are the key set last, `LASTKEY`): its chords
  (`CHORD`: `start`, `length`, `degree`, `type`, and `accidental` and `inversion`, each written only while it isn't 0)
  and the keys they are in (`CHORDKEY`: `start`, `keyRoot`, `keyScale`). Read in any order (the lane's readers sort each
  kind by its start), one of a kind for a start (a chord's or a key's key is its start); a number that is absent or none
  reads as its description says (a `start` of 0, a `length` of 4, a `degree` of 1, an `accidental` and an `inversion` of
  0; a key without a `keyRoot` is none), and a property or an element Phazite doesn't know on the lane or an entry isn't
  kept. An empty `CHORDLANE` is a lane still. Phazite writes the chords first, then the keys, each kind in the lane's
  order;
- `MERGING`, while a merge taken into the song waits for its version: what it merged, where, and the song before it
  (a piece in the project's Versions folder), as [versions-format.md](versions-format.md) says (section 8). It goes in
  and out of the song with the merge's undo step, is no part of a version's song, and is read as untrusted: one that
  doesn't hold together waits for nothing.

**Where the song stands in its versions.** `versionsBranch` on `PHAZITE` is the id of the branch of the project's
versions the song is on (32 lowercase hexadecimal digits), and `versionsBase` the id of the version it grew from (64
lowercase hexadecimal digits), which its changes are worked out against; neither before the first version. They go with
the song into its file, its autosave, its backups and the song left on a branch, so that whichever of them opens says
where it stands; a version's own song holds neither. They are no change to the song (an uncounted property): Phazite moves
them without an undo step as a version is saved, a branch made or switched to, Undo Last Version or Reset Branch to Last
Readable Version run, and writes them into the project file at once while the song has no other unsaved change (else with
the next save and autosave); only Take the Newer Versions moves them in an undo step. Text of another form is left out as
the file opens. Where they name a branch or a version the Versions folder hasn't, or a version that can't be read, the song
takes the branch the folder's `current` file names and its last version ([versions-format.md](versions-format.md)).

**Time** is in beats from the song's start, as doubles, a beat being a quarter note whatever the time signature, as
MIDI files and DAWproject count it, so that the song keeps its notes on their beats when its tempo changes. A tempo
(`bpm` on `TEMPO`) counts quarter notes a minute, and a time signature (`TIMESIGNATURE`) only makes its bars
`numerator` x 4 / `denominator` beats long (3 in 6/8, 3.5 in 7/8). An audio clip's part of its file is in seconds of
the file.

**Track colours.** A track's, a section's and a version branch's `colour` is a key of the track palette, written as
its word: `orange`, `skyBlue`, `bluishGreen`, `yellow`, `blue`, `vermilion`, `reddishPurple` or `gray` (Okabe and Ito's
colours, in the order new tracks take them). The file holds what the colour means, not a shade: each look of the window draws
a key in a hue of its own. A track without one shows its row's place in the palette, counted round; a section without one,
its role's. A track preset keeps its track's word where the track has a colour of its own. Another DAW gets each key's
exchange colour (Okabe and Ito's value: `skyBlue` is `#56b4e9`), and a colour from another DAW opens as the key nearest to
it, measured in OKLab.

**MIDI channels.** A MIDI clip's `NOTE` and `CONTROL` (a controller event: a controller, the pitch wheel, pressure or a
program change) each play on a MIDI channel, `channel`, from 1 to 16 as musicians count them; one without it is on
channel 1, which Phazite never writes. A `CONTROL` of kind `programChange` plays: its `value` is the program, 0 to 127. A
`value` past its kind's highest (16383 for the pitch wheel, 127 for the others) is that as the song opens, and a `number`
goes from a kind that has none (all but a controller and a note's pressure).
Phazite writes a clip's `NOTE` elements, then its `CONTROL` elements, after its warp markers, each kind in
its order (a note's place among the notes means nothing; the controllers' values keep theirs, which is the order they
play in at one beat); a reader takes them in any order.

**IDs.** Every track, clip, note (within its clip), device, container, chain, send, modulator, macro and section has an
ID, a positive 64-bit number the song gives (`nextID` on `PHAZITE` is the next), never twice. What one element says of
another names it by its ID. Copies get new IDs; the rules of which properties hold or name an ID are data, in
[`tests/golden/format/song-rules.json`](../tests/golden/format/song-rules.json). `idNumbering` on `PHAZITE` says which
numbering the IDs are in: none until Phazite gives a song's IDs anew as it opens (section 7, "IDs"), then a stamp of 16
lowercase hexadecimal digits that Phazite makes each time it does, the first 16 of the SHA-256 of the song's project text
as it was before. It is part of the song, so a version's song holds it too. Two songs with different stamps (none being
one of them) are in two numberings: their IDs below 2^61 are as they were, but those from 2^61 up were given anew in one
of them (or differently in each), so an ID can't be relied on to name the same item in both, and Phazite matches the items
of two songs by ID only where their stamps are the same ([versions-format.md](versions-format.md), section 5).

**View state and how the song plays** (track heights, the grid, where a device's window was; the loop, the metronome,
where playback starts), and where it stands in its versions, are saved, but are no change to the song: the rules list them
as `uncountedProperties` and `uncountedElements`.

**The description.** Every element and property a song holds is described once in Phazite's code
(`src/model/base/internal/Schema.h`), and
[`tests/golden/format/song-schema.json`](../tests/golden/format/song-schema.json) is that description as data, the test
vector for the song's names, types and ranges: `elements`, each with its `name`, the elements it goes `in` (none for
`PHAZITE`), its `kind` (`song`, `view` or `state`) and whether it is `counted` as a change with everything in it; and
`properties`, each with its `name`, the elements it is `on`, its `type` (`bool`, `int`, `int64`, `float`, `double`, `text`
or `bytes`, in base 64), its `form` where it is more than its type (`ownID`, an item's own ID; `songID`, another ID of the
song's it holds; `idName`, the ID of another item it names, an `int64` or, as `text`, its decimal digits (a lane's, a
curve's, a modulation's and a MIDI link's `device`: `"1042"`); `words`; `hexID`, so many lowercase hexadecimal `digits`;
`colour`; `numbers`, separated by spaces), its `range` (`low`, `high`, `whole`, what a value that is no number becomes,
whether one outside goes rather than being brought in, and `powersOfTwo`), its `words`, its `default` where it has one,
its `kind`, and whether it is `counted` (or the elements it is `uncountedOn`). A family of names made in a loop (a drum
pad's sounds) is one entry, named by its pattern (`pad<note>Sound<layer>`), with the count of its `names`. A file whose
values keep to it opens as it is; one outside it opens kept to it (section 7). Elements sorted by name, properties by name
and elements.

## 4. Devices

A track's devices are `DEVICE` elements in the order the sound goes through them, an instrument first, with containers
(`CONTAINER`, each with its `CHAIN`s, then its macros) among them, written right after the track's clips and before its
other children (a folder's before the tracks in it), as the song holds them (in its devices' area, each by its ID,
each owner's in its order). A device's `SOUNDS` is written before its `VALUES`, and a plug-in's `VALUE` children
after both.

A device's `soundName` is what its sound is called: the name of the preset it was given last, or of the instrument or the
sample a sampler was; none for a device as it was added. A track without a `name` is called by its instrument's in
Phazite's window, which the file doesn't say.

**Phazite's own devices** have a `type` ("phaziteSynth"), and their values set by hand in a `VALUES` child, a property
for each parameter by its ID; a parameter at its default isn't written. A number is its value; **a choice is written by
its name** ("Low Pass", "1/8D"), so that what it means doesn't hang on the choices' order.
[`tests/golden/format/devices.json`](../tests/golden/format/devices.json) lists every device's parameters, their ranges,
their knobs' scales (`scale` "logarithmic", or a `midpoint` halfway along), defaults and choices' names. A device's
sounds and files are in a `SOUNDS` child; a sampler's `instrument` there names the instrument's file it plays in its
Instrument mode, where it is (below).

**A plug-in** is a `DEVICE` of `type` `plugin`, naming the plug-in by its `format` ("VST3"), `name`, `manufacturer`,
`identifier` (its file on the computer it was added on) and `uid` (JUCE's number for it, which for a VST3 is made from
its class ID); `formatID`, its ID in its format (a VST3's class ID, 32 hexadecimal digits); and `version`, the version of
the plug-in that made its state. Phazite finds the plug-in by its format, `uid` and maker first, wherever this computer
keeps it, then by its file and name, then by its name, maker and format. Its `state` is the plug-in's own, in standard
base 64 (RFC 4648): for a VST3, **its preset file**, a `.vstpreset` as the VST3 SDK writes one ("VST3", the version, the
class ID, the processor's and the controller's chunks and their list), which any VST3 host reads and which DAWproject
holds too. Its `VALUE` children are the values set by hand of the parameters Phazite moves, by the plug-in's own
parameter IDs, written after its other children and sorted by their parameters (numbers as numbers: `"2"` before
`"10"`), as the song holds them (in its devices' store: one value each, in no order of its own).

## 5. Presets

A preset (`.phazitepreset`) is JSON of its own, made to outlive changes inside the song: a device by its type, every
parameter by its ID (a choice by its name), a plug-in by its identity with its state as above, and containers, modulators
and macros as Phazite names them. Phazite makes new IDs as it loads one. A track preset holds its track's colour as the
palette's word (`"colour": "skyBlue"`), none where the track has none of its own: that preset loads as a track that shows
its row's colour.

## 6. Other DAWs

DAWproject is how a project goes to and from other DAWs ([versions.md](archive/versions-plan.md#dawproject-with-versions)): what they
can't hold (Phazite's own devices, containers, modulators, the chord lane) goes as bounces beside the notes. A VST3's
state goes into a DAWproject as it is, since both hold its preset file.

## 7. A file that breaks the rules

Phazite opens projects that others made, so it takes every project file as untrusted, its own included. A file that
isn't XML (section 2), or whose element isn't `PHAZITE`, is refused with a reason. Any other is made consistent as it
opens, by the loader's passes on what the reader read (`makeDocumentConsistent()`, in
[`src/model/project/internal/SongLoader.h`](../src/model/project/internal/SongLoader.h)), before each part of the song
is read into its values, with no undo step; a file Phazite wrote is consistent already and comes through unchanged:
- **Places and kinds:** an element Phazite knows, where `Schema.h` doesn't put it, or a device or modulator of a type
  Phazite hasn't, is left out with all it holds (a clip anywhere but on a track: a folder holds none); an element or a property of a type Phazite doesn't know goes as the song opens (section 2); a property that should be one of a set of words
  (a track's kind, a clip's) and isn't is left out, a track without a kind becoming a track or a folder; text between
  tags is dropped. Of two elements of one parent with one key that isn't an ID (two `TRACKS` or `MASTER`, two lanes of one
  parameter, two tempos on one beat), the first stays; the other goes with all it holds, and what names something in it
  names what the song hasn't ("References" below). Of two curves of one parameter or two MIDI links of one controller, the
  first stays that the rules below leave (section 3).
- **Numbers:** each number `Schema.h` gives a range is brought within it, made whole where it is an integer, and one
  that is no number at all takes its default (a tempo of 0 opens at the slowest tempo, one that is no number at 120
  BPM). A channel's volume and a send's level are held to -100 to +6 dB, places to a million beats, every value set by
  hand to its parameter's range and every automation point to 0..1 (one that is none or no number is left out,
  and a curve without points goes), and a value or a curve of a parameter its device hasn't is left out; a step
  sequencer's steps are held to -1..1 (one that is no finite number becomes 0) and a sampler's slices to 0..1 (one that
  is none is left out), each in place, the others as they are written; `versionsBranch`, `versionsBase` and
  `idNumbering` that aren't ids of their form are left out. First of all, before any number is read, a
  number whose exponent has ten digits or more ("1e12345678901", which JUCE's reader of numbers can't count) is taken as
  JUCE's reader takes it, past every number for an exponent above 0 ("0e12345678901" too, which that reader reads as
  infinity) and 0 for one below, and so as no finite number; a name that reads as one stays as it is.
- **Switches:** a switch written another way than Phazite writes it ("true", "false", "yes") is written as Phazite
  writes it, as it plays: "1", or "0" or none where Phazite leaves one that is off out; so that the versions, which
  compare text, see no change where there is none.
- **IDs:** an item without an ID, or with one another item holds, gets a new one (a track that does is no longer frozen,
  as its frozen file is found by its ID); IDs stay below 2^62, and `nextID` is set past every ID the song holds (an ID
  past 2^61 inside an element Phazite doesn't know isn't counted). A song whose IDs or `nextID`
  reach 3 * 2^60 gets, once, a new ID for every one at 2^61 or past it (an item's, a fader's, a VCA's, an alias group's,
  a note's, the same in each clip of its alias group), counted on from past every ID it holds or names below 2^61, and
  what named each names its new one (a name of none of them goes); a merge waiting in it goes; and the song is stamped
  with its new numbering (`idNumbering`, made from the song as it was, so that the same file gets the same IDs and the
  same stamp at every opening). Any other file's IDs and `nextID` stay as they are, so a song can never run out of IDs. A
  file with IDs just below 3 * 2^60 (another program's, or Phazite's after a session on one) opens as it is, and what that
  session made gets its new IDs at the next opening, once (`renumberMark` in `src/model/base/internal/Schema.h` says what
  that costs); the versions saved before then keep the IDs as they were, without the stamp, and Phazite restores no line
  from them and merges none of them. An ID written another way ("12.0", "012") is written as its whole number, as it is read (one that
  reads as no ID, such as "+12", which reads as 0, gets a new one, and what names it is dropped).
- **References:** a lane, a curve or a modulation of a device the song hasn't (a curve of any owner it hasn't: a
  device, a chain, a fader or a VCA, a send, a modulator or a macro), is left out, and a sidechain or a pad's track
  that names a device the song hasn't is cleared, and so is a sidechain the model would refuse: a device that would
  hear its own track's sound round a loop (on a drum sampler's track, listening to one of its own pads' tracks, say).
  A track's `output` the model would refuse is cleared: on a plain folder (a `0` too), or naming no track the song
  has, itself, a plain folder or the master; and a send the model never makes is left out: to a track the song hasn't,
  on or to a plain folder, to its own channel, or a second one from a channel to another (the first stays). Then what
  closes a loop of sound (through outputs, buses, sends and pads' tracks): a pad's track whose sound comes back to its
  sampler through folders and other pads' tracks alone loses its `padDevice` and `pad`; while a channel's `output`
  leads back to it, the first such in the song's order is cleared; then each send whose sound would come back to its
  channel through what is left and the sends before it is left out, in the song's order (by its channel's place, then
  its own among the channel's); and the sidechains left making loops after them.
- **Modulators and macros:** each `MODULATOR` and `MACRO` is written as Phazite writes what the song holds of it,
  where it holds anything else: a value set by hand at its parameter's default is left out (and a `VALUES` left empty
  with it), and so is a choice written as its number's text ("2" rather than its name); its steps and each modulation's
  amount are rounded to a ten-thousandth, zeros at the end of its steps are left out and steps past the 64 a step
  sequencer has are cut; one modulation of each parameter stays (the first), and one that names no parameter goes; a
  property or an element Phazite doesn't know in it goes; and its `VALUES` comes before its `MODULATES`, so a file
  that held them the other way round has them in that order from its first save. Where it is and what it modulates
  stay as the file has them (a macro on a folder, a modulation of another channel's device, which plays nothing). A
  track's, the master's and a container's modulators and macros are written after its other children, in the order it
  holds them (modulators and macros together, as they were made), and before a track's sends; a file that held one
  elsewhere among them has it there from its first save.
- **Sends:** each `SEND` is written as Phazite writes what the song holds of it, once its ID is its own and it is one
  the model makes ("References" above): its `level` is rounded to a ten-thousandth of a decibel (as a send's knob sets
  one) and left out at 0 dB, `preFader` is left out while it is off, a level written in more digits than the float it
  is read as is written as that float, and a property or an element Phazite doesn't know on it goes. A track's sends
  are written after all its other children, its modulators and macros among them, in the order it holds them (the
  order they were added); a file that held one elsewhere among them has it there from its first save.
- **Devices, containers and chains:** each `DEVICE`, `CONTAINER` and `CHAIN` is written as Phazite writes what the song
  holds of it, where it holds anything else, once the ranges above have brought its numbers within theirs:
  - its own properties that the song's value of it covers (a device's `id`, `type`, `off`, `sidechain` and `soundName`; a plug-in's
    `format`, `name`, `manufacturer`, `identifier`, `uid`, `instrument` and `mix`; a container's `id`, `name`, `off`,
    `mix`, `split` and `instrument`; a chain's `id`, `name`, `volume`, `pan`, `crossover`, `lowKey`, `highKey`,
    `lowVelocity` and `highVelocity`) are written as Phazite writes them: one at its default goes (`off="0"`,
    `instrument="0"`, `mix="1"`, a `sidechain` of `0`, a chain's `volume` and `pan` of `0`, a range's end, and one brought
    to it, `lowKey="-5"` as `0`); a number in more digits than its float holds is written in the fewest that read back
    as it (`mix="0.30000001"` as `0.3`, a chain's `volume`, `pan` and `crossover` the same); a switch Phazite writes as
    `1` is written so; and one Phazite always writes, even while empty, is added where the element lacks it (a
    plug-in's identity, `format`, `name`, `manufacturer` and `identifier` empty and its `uid` as `0`, a container's
    or a chain's `name` empty);
  - a device's `VALUES` and `SOUNDS`: a value set by hand at its parameter's default is left out, a sound of a property
    the device's type hasn't (a sampler's `pad36Sound`) or an empty one is left out, a `VALUES` or a `SOUNDS` left empty
    goes, and a property or an element Phazite doesn't know in either goes; a plug-in's `SOUNDS` goes, as its `VALUES`
    does (it plays neither); and a device's `SOUNDS` is written before its `VALUES`, so a file that held them the other
    way round has them in that order from its first save;
  - what the devices' store holds of it is written as Phazite writes what the song holds of it (one rule, the one the song
    reads it by: `keepStoreAsHeld()` in `src/model/base/DeviceStoreValue.cpp`): a plug-in's `VALUE` children are written
    after its other children, sorted by their `parameter` (numbers as numbers: `"2"` before `"10"`), one of each
    parameter; a `state` that isn't base 64 of some bytes goes, and is written in the base 64 Phazite writes (no other
    text of the same bytes); an empty `formatID` or `version` goes; a chain's `mute` or `solo` written off (`"0"`) goes; a
    store's property or a `VALUE` on a device that isn't a plug-in goes; and a device's `windowX` without its `windowY`
    gets a `windowY` of `0`, a `windowY` without its `windowX` goes;
  - what neither covers goes from the first save, as the song holds its devices as values and nothing reads it: a `mix` on one of Phazite's own devices (whose mix is its `VALUES`' `mix`), a property Phazite doesn't know
    on a `DEVICE`, a `CONTAINER` or a `CHAIN`, and an element Phazite doesn't know in one; a device's window's place
    (`windowX`, `windowY`) stays;
  - a track's and the master's devices and containers are written right after its clips and before its other children,
    in their order: a file that held a track's `LANES` before its devices, or a folder's tracks before its devices, has
    them after its devices from its first save.

  A file Phazite wrote holds each of them so already, and comes through without any of them read whole.
- **Tracks and the master:** each `TRACK` and the `MASTER` is written as Phazite writes what the song holds of it, where
  it holds anything else, once the ranges and words above have brought its numbers within theirs and its IDs are its own:
  - its own properties (a track's `id`, `kind`, `name`, `colour`, `bus`, `output`, `volume`, `pan`, `fader`, `vca`,
    `keyRoot`, `keyScale`, `input`, `monitoring`, `padDevice` and `pad`; the master's `id`, `fader`, `vca`, `volume` and `pan`): one
    at its default goes (a `volume` of `0`, or the master's of `-3`, its level where it has none; a `pan` of `0`, `bus="0"`,
    an empty `input`); a number in more digits than its float holds is written in the fewest that read back as it
    (`volume="-6.0000001"` as `-6`); a `colour` that is none of the track palette's words (section 3; `ff00ff00`, `red`,
    `SkyBlue`, which is in another case) goes, the track taking its row's colour; a `keyRoot` without a `keyScale` gets `major`, as the track's key read it, and a `keyScale` without a
    `keyRoot`, which no key read, goes; a `name` stays as written, empty too;
  - its switches (a track's `mute`, `solo` and `frozen`, a track's and the master's `automationMode`): one written off
    (`mute="0"`) goes;
  - its view (a track's `height`, `collapsed`, `pinned`, `drumMode`, `drumOrder` and `drumHidden`; the master's `height`
    and `collapsed`) and each `LANE` of its `LANES` (`device`, `parameter`, `height`, `collapsed`): as Phazite writes
    them, a lane's `collapsed="0"` going; an empty `LANES` goes (the song holds its lanes as a list,
    none for none), and its `LANES` is written after its clips, its devices and a folder's tracks, before its modulators
    and its sends, so a file that held a folder's `LANES` between its tracks has it after them from its first save.
    Phazite's own writers write none for a `pinned` switched off, an empty `drumOrder` or `drumHidden`, and a lane's
    `height` set back to its default (`48`), where they wrote `pinned="0"`, `drumOrder=""` and `height="48"` (a
    `collapsed` switched off is written `"0"` still, as it always was); a file that holds one of those keeps it as it is;
  - a property of a track's alone on the `MASTER` goes (its `kind`, `name`, `colour`, `bus`, `output`, `keyRoot`, `keyScale`,
    `input`, `monitoring`, `padDevice`, `pad`, `mute`, `solo`, `frozen`, `pinned`, `drumMode`, `drumOrder` and
    `drumHidden`): what no master holds, which Phazite's code read on it all the same, and which the song doesn't hold, so
    that every reader reads the master alike (none of these is ever written on it by Phazite);
  - what the song's values don't cover stays as the file has it: the elements in it, and a property Phazite doesn't
    know.

  A file Phazite wrote holds each of them so already, and comes through without any of them read whole. A `keyScale`,
  on a track, on `LASTKEY` and on a `CHORDKEY`, is one of the scales' saved names (`major`, `minor`, `dorian`, `phrygian`,
  `lydian`, `mixolydian`, `locrian`, `harmonicMinor`, `melodicMinor`): another word goes as the song opens, and reads as
  major, as it did.
- **The song's own** (`PHAZITE`'s properties but `nextID`, and its `LASTKEY`, `PIANOROLL` and `MERGING`): written as
  Phazite writes what the song holds of them, once the ranges and words above have brought them within theirs and the
  first of two of one of those elements has stayed (one rule, the one the song reads them by: `keepSongOwnAsHeld()` in
  `src/model/base/SongOwnValue.cpp`): `loop`, `metronome` and `patternsKeepTheirSpeed` written off (`"0"`) go; an empty
  `notes`, `outline` or `lastInput` goes; `playStart` is held to 0 to a million beats and goes at 0 (a project opens
  at the song's start anyway); a `loopStart` or a `loopEnd` without the other, or a `loopEnd` not past its `loopStart`,
  goes with the other (the loop plays the song, as it did); the playlist's grid on `PHAZITE` and a `PIANOROLL` with some
  of the five grid properties (`gridSnap`, `gridAdaptive`, `gridOffset`, `gridStep`, `gridTriplets`) get the others at
  their defaults, and a `PIANOROLL` with none of them goes (a `gridStep` that is none of its words goes first, so a
  grid that held only that holds none); a `LASTKEY` without a `keyRoot` goes (it holds no key; one with a root and no
  `keyScale` stays so, read as major); an empty text on `MERGING` goes (one without its `version`, `head` or `before`
  stays as it is: no merge waits, the versions say so, and Cancel Merge takes it out). A property or an element Phazite
  doesn't know on `PHAZITE`, `LASTKEY`, `PIANOROLL` or `MERGING` goes as the song opens (section 2).
- **Alias groups:** the clips of a group (`link`) hold the same notes and controllers' values, and its audio clips play
  one file alike: they share their `file` (the path as written, compared as text, whether the file is there or not),
  `tempo`, `pitch`, `reversed` and `WARP` markers. Each keeps its own place, the part of the file it plays (`fileStart`,
  `fileEnd`), `gain`, fades, `mute` and `take`. Renaming a clip writes the same `name` into every clip of its group,
  but a clip on a track of that name holds none, as a clip without a `name` is named after its track; the loader
  doesn't compare names. A clip of another kind than the group's first clip in the song's order, or whose `NOTE` and
  `CONTROL` elements differ from that clip's (in a property, in number or in order), or an audio clip whose `file`,
  `tempo`, `pitch` or `reversed` (each as read, its default where it has none: no tempo, 0, forwards) or `WARP` elements
  (in a property, in number or in order) differ from that clip's, is made a clip of its own: its `link` is left out and
  what it holds stays. A group left with one clip, its only clip loses its `link`.
- **Sound files:** a path is judged by where it leads, its `..` steps walked, never by its text alone. A sound file named
  on a network path, or by a path that climbs out of where it starts (out of the project's folder with `..`, out of the
  home folder after `~/`, above a full path's root), or by `~/` and a root, a drive or a share (`~/C:/...`,
  `~///server/share/...`), is named `Audio/<its name>` instead, its name unchanged, so it is never looked for there;
  the Project view lists it as missing until it is located. A full path within its root stays as it is, and so does one
  from the home folder that stays within it (`~/Music/Kick.wav`). An audio clip that names no file is left out.
- **A sampler's instrument** (`instrument` on its `SOUNDS`): an SFZ file, named where it is and never copied into the
  project, by the same rules as a sound file (within the project's folder relative to it, `~/` and the rest under the
  home folder, else its full path). One that leads elsewhere by those rules, or whose name ends in neither `.sfz` nor
  `.phaziteinstrument` (in any case), is left out, so the sampler names none; one that isn't there stays, and its load
  says so.
  An instrument in Phazite's sound packs (`Documents/Phazite/Packs`, where a pack such as Phazite Grand Piano is
  installed) is named by its pack instead, `pack:` and its path from the packs' folder, its pack's folder first
  (`pack:Phazite Grand Piano/Grand Piano.sfz`), so that the song finds it in another computer's packs, wherever they
  are. That form is judged by its text alone: at least two pieces joined by `/`, none empty, `.` or `..`, of dots and
  spaces alone, starting with `~`, or holding a `\`, a `:` or a control character, so never a full path, a network
  path or one that climbs out of its pack; one that breaks those rules is left out. One whose pack isn't installed
  stays, plays nothing, and its notice and the Project view offer the pack. A preset names it the same way. One of
  Phazite's own instruments, which come with it, is named in the same form, its pack `Phazite`
  (`pack:Phazite/Nylon Guitar.phaziteinstrument`), which every Phazite reads from its own folder, never from a pack's.

A preset is untrusted too: its volumes are held to the same range, and a sound it names on a network path, or one that
isn't an audio file, is refused without being opened. A DAWproject's `project.xml` and `metadata.xml` are read only up
to 256 MB each, and what it unpacks only up to what an archive of its size can hold; and a DAWproject Phazite writes is
refused before it is written, and before its bounces are rendered, where it would hold 4 GB or more, or more than 65,534
files, which the zip writer can't hold (and 65,535 a reader takes for ZIP64's marker). The rules are stated a second
time, apart from the loader, in [`tests/SongCheck.h`](../tests/SongCheck.h), and the readers are fuzzed in every test
run ([`tests/FuzzTests.cpp`](../tests/FuzzTests.cpp)).
