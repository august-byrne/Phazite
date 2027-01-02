---
title: The browser and plug-ins
description: Finding sounds and presets, filters, previews, favorites and collections, Swap, the Sound Generator, Phazite Sounds and more sound packs, plug-ins, and free plug-ins to install.
sidebar:
  order: 9
---

The browser finds sounds, presets, instruments and effects, plays a sound before you use it, and puts things into the
song. It is a view of the left panel: click its icon in the activity bar down the window's left edge, or press
**Ctrl+F** to show it with the cursor in its search field.

## The places

The browser is laid out like a file explorer: a search field, the filters, a tree of places, and under the tree the
selected sound and the preview's controls.

| Place | Holds |
|---|---|
| Favorites | What you starred |
| Recent | The last items you put into the song |
| Collections | Your named sets, then **New Collection...** |
| Sounds | The free Phazite Sounds, once downloaded, by their folders (Drums, Loops...); until then a row that downloads them. Then a folder for each other sound pack you installed (Phazite Grand Piano, and those from **Get More Sound Packs...**), with its sounds or its instruments; then **Get More Sound Packs...** |
| Instruments | Phazite's instruments, and the instrument plug-ins found by scanning, each with its presets; then the SFZ instruments in your folders and the sound packs' instruments; then **Get More Plug-ins and Sound Packs...** |
| Effects | Phazite's effects, and the effect plug-ins found by scanning, each with its presets; then **Get More Plug-ins and Sound Packs...** |
| Track Presets | Your track presets |
| Other Presets | Only while there are some: your presets that belong to no device listed |
| Your folders | Each folder you added, as it is on disk |
| Add Folder... | Adds a folder of your sounds |

One click opens a folder. A folder you added has **Remove from the Browser** in its right-click menu.

**Presets live under what they are for.** A device that has presets shows a chevron: click the chevron (or press
**Right**) to open its presets, the ones that come with Phazite and your own in one list, by name, with Phazite's in
folders by kind of sound (Bass, Lead, Pad...). A click on the device's name selects it, and **Enter**, a double-click
or a drag adds the device as it starts. Presets of containers show under **Container** at the top of Effects, and
under **Instrument Container** at the top of Instruments, once you have saved some. A device's row lists its folder of
presets, so a preset you save into another device's folder shows under that device. A plug-in's presets are in its own
folder in `Plug-ins`, so a plug-in called "Reverb" keeps its presets apart from Phazite's Reverb. **Other Presets**
holds your presets kept elsewhere: at the top of your presets folder, or in a folder of a plug-in that isn't scanned
(yet). Once you scan that plug-in, its presets show under it.

Your own presets have **Rename...** and **Delete Preset** in their right-click menus. A preset renamed keeps its sounds
(its folder of sounds takes the new name with it), its star and its collections; one deleted goes to the recycle bin
with its sounds, after Phazite asks. The presets that come with Phazite can't be renamed or deleted.

## Search and tags

Type in the search field to list what matches across the sounds, the presets, the folders and the devices: every word
you type, in any order, in a name, its tags or the names of the folders it is in. The best matches come first: names that
start with what you typed, then names with a word that does, then everything else that matches, with folders last. The
list shows the best 200; where there are more, its last line says how many ("The first 200 of 3,412"), so type more
words to find fewer. Typing never waits for the search, which runs while you type. **Down** or **Enter** moves from the
field to the results of what you typed last.

Phazite tags each sound from the words in its name and its folders' names: what it is (Kick, Snare, Clap, Hat, Cymbal,
Tom, Percussion, Bass, FX, Foley, Vocal, Synth), loop or one-shot, its tempo ("120 BPM") and its key ("F# minor"). WAV
and AIFF files that carry loop data give their key and tempo too. Search finds tags, so "kick loop" finds a kick loop
in a folder called Loops.

## Filters

Under the search field is a chip for each of **Type**, **Loop**, **Tempo** and **Key**. A chip opens a menu of the
values the sounds shown have, each with how many sounds have it, so a filter never leaves you with nothing. A chip
that is set shows its value; its x takes it away, and **Clear** takes away every filter and the search. Filters are
not kept from one start of Phazite to the next. The first time Phazite looks through a large library, it reads the
sounds' loop data after their names, those of the folders you have open first: until it is done, the Loop, Tempo and
Key menus say "Still looking through your sounds...", as more may come.

While a filter is set, each place lists its matching sounds as one list, its folders' sounds within it.

## Preview

| Gesture | Does |
|---|---|
| Click a sound, or move to it with the arrow keys | Plays it |
| Click a loop that is playing | Stops it |
| Click a one-shot again | Plays it again |
| **Escape** | Stops the preview |
| Play or stop the song | Stops the preview |

- **Loops play in time** with the song's tempo, stretched as their clips would be, and keep their own pitch. While the
  song plays, a loop you start plays along on the song's bars.
- **One-shots play as they are.**
- **MIDI files** play on Phazite's synth, in time.
- The headphones switch under the tree turns previews off; the fader beside it sets how loud they play (a
  double-click sets -6 dB).

Under the tree, the selected sound shows its waveform and a line of what it is: a loop, at what tempo and how many
bars, or a one-shot; how long it lasts; its sample rate, bits and channels.

## Putting things into the song

**Drag and drop:**

| Dropped on | What happens |
|---|---|
| Empty space below the tracks | A new track, with the sound as a clip or the device on it |
| A track | A sound becomes a clip at the grid line before the pointer; a device goes on the track |
| A mixer channel | A device goes on the channel |
| One of the drum sampler's pads | The sound becomes the pad's sound |
| The Amp | The sound becomes its cabinet, the impulse response of a speaker. [Captures](devices/amp.md) come from your file explorer |
| The Reverb's picture | The sound becomes the space the Reverb plays (its Impulse space): a recording of a room, or any sound. Its Decay stays in seconds: a sound longer than the Decay fades out there, a shorter one plays whole (the picture's handle stops at the sound's end, and its hint says how long the sound is) |

**Enter** or a double-click puts a sound on the selected track where playback starts (or on a new track), and a
device or a preset onto the selected track. **Add to the Song**, in an item's right-click menu, does the same.

**SFZ instruments.** An SFZ file is an instrument of many recordings (a piano sampled key by key, say), which you can
download from many places. Wherever the browser lists your files it lists an SFZ file as an instrument, with a piano
icon; the recordings it plays stay listed as sounds beside it. Instruments lists them all too, after Phazite's instruments
and your plug-ins (Effects never does). An instrument isn't previewed: its hint says so. The filters are for sounds, so
they don't find instruments: search for one by name instead.

| You | What happens |
|---|---|
| Double-click it, or press **Enter** | A new track named after it, with the Sampler playing it (its Instrument mode); one undo step |
| Drop it below the tracks or on the master | The same |
| Drop it on a track | The Sampler playing it takes the place of the track's instrument. On an audio track or a folder, which hold no instrument, it goes on a new track below it, as the hint bar says while you drag. A frozen track takes it and plays live again |
| Drop it on a Sampler's window, or on its slot in the Devices view | That Sampler plays it. On a frozen track's Sampler, the track plays live again, as the hint bar says while you drag. Over another device, the hint bar says why it does nothing there |

The instrument loads in the background: the Sampler's window shows how many of its files are read, then a map of its
regions over a keyboard. Swap doesn't try instruments.

A track dragged from the playlist into the browser is saved as a track preset, which then shows under Track Presets.

## The plug-in picker

**Add Instrument or Effect** (**F8**) opens a small search over every device: Phazite's own and your plug-ins. Type
part of a name or a maker's name, move with the arrow keys, and press **Enter** (or click) to add it to the selected
track, or to a new one. **Escape** closes it.

## Favorites and collections

- **Favorites:** click the star at the end of a row, or choose **Add to Favorites** in its right-click menu.
- **Collections** are your own named sets of sounds, presets, folders and devices. Right-click an item, **Add to
  Collection**, then a collection (ticked where the item is in it already; choose it again to take it out) or **New
  Collection...**. A collection's own menu has **Rename...** and **Delete Collection**; its sounds stay where they are
  on disk.
- A sound renamed or moved on disk stays in its collections and among the favorites, once the browser finds it again.

## Swap

Swap tries sounds or presets in place in the song, so you hear each one in the mix before you choose.

- **On a drum pad:** the **Swap** button in the drum sampler's editor.
- **On one of Phazite's own devices:** **Swap: Try Them in Place**, the first item of its **Presets** menu.

While a swap is open, a strip over the browser's search says what is being swapped, with **Keep** and **Put Back**. Move
through the browser with the arrow keys or click: each sound (for a pad) or preset (for a device) plays in its place,
in the beat while the song plays, or on its own while it is stopped. A pad's swap lists sounds of the same type; a
device's swap lists its presets alone, as its row in Instruments or Effects lists them, every folder open.

| To | Do |
|---|---|
| Keep what you are hearing | **Enter**, a double-click, or **Keep**: one undo step |
| Go back to what was there | **Escape** or **Put Back** |

Any other change to the song while a swap is open keeps what you were trying and ends the swap.

## The Sound Generator

**Add > Sound Generator** makes drum sounds. Its window stays open beside the song.

1. Type what you want to hear, such as "punchy dark kick". Or pick a drum from the list and click the words that fit it.
2. Click **Generate**. It makes five sounds, or as many as you set beside it, up to 24.
3. Click a sound to hear it. Drag it onto a track, or onto one of the drum sampler's pads.

| To | Do |
|---|---|
| Hear each sound in your beat | Select the track with your drum sampler and switch **Try on** that track on. A sound you click plays on the pad for its drum. Switch **Try on** off and the old sound is back |
| Leave the sound you are trying on its pad | **Keep**: one undo step |
| Keep a sound in the project | **Keep**, while you try none on a pad. **Recent** lists it |
| Use a sound in other songs | **Star** puts it in **Favorites** and its file in `Documents/Phazite/Generated Sounds` |
| Make the others again | **Lock** the ones you like, then **Generate** |
| Get more sounds like one of them | **More Like This**. The slider sets how different they may be |
| Give the next sounds the pitch or the length of one | Click that sound, then switch on **Pitch** or **Length** after **Hold**. Six other things can be held too |
| Get back the sounds you had before | **Back** |

**Fit the song's key and tempo** tunes kicks, 808s and toms to the song's key, and keeps each sound short enough for the
beat.

## Phazite Sounds

Phazite Sounds are 85 free drums, loops, effects and foley sounds to start with. You can use them in anything you
release. They are a separate download, only when you ask: from the download's row under
Sounds in the browser, the Welcome window, or **Help > Phazite Sounds**. Once installed, Sounds lists their folders. On a computer without a connection, download the zip from
the [phazite-sounds releases](https://github.com/august-byrne/phazite-sounds/releases) elsewhere and use **Install
from a File...** on the Welcome window's Phazite Sounds page.

**Phazite Grand Piano** is a second pack: a concert grand sampled key by key at four strengths, with the strings'
resonance while the sustain pedal is down, about 73 MB. The **Grand Piano** preset (under the
Sampler, in Keys) plays it. Until it is installed, that preset shows a small download mark, and its hint says what it
needs; pick it any way (Enter, a double-click, a drag onto a track, Swap) and a card offers the pack, with
**Download** and **Cancel**. Once the pack is in, the preset goes where you put it, as if the pack had been there. The
Welcome window and **Help > Phazite Sounds** list it too, and a project that plays it on a computer without it says so
and offers it in the Project view. The browser lists the pack under Sounds with its instrument; its recordings aren't
listed or found by search, so a search for a kick doesn't wade through piano notes.

## More sound packs

**Get More Sound Packs...**, the last row under Sounds (and in each sound pack's folder there), or **More sound
packs...** on the Welcome window's Phazite Sounds page, opens the same page as **Get More Plug-ins and Sound Packs...**
with **Sound Packs** chosen. All of them are free, and you can use them in anything you release. Type a style into the
field at the top, such as "UKG", "amapiano" or "psytrance", and only the packs that have it stay.

**Sounds and loops** come first. Besides Phazite Sounds, there is a pack for each of these:

| Pack | Music it is for |
|---|---|
| Phazite Cinematic | Film, trailer and game music |
| Phazite DnB | Drum and bass, from jungle and liquid to jump-up and neurofunk |
| Phazite Dubstep | Dubstep, from deep to riddim and tearout, with grime and future garage |
| Phazite Future | Future bass, from festival to kawaii |
| Phazite Hip-Hop | Hip-hop, from boom bap and lo-fi to funk and electro |
| Phazite House | House, from deep and acid to big room, with UK garage, bass house, G-house and UK bass |
| Phazite Latin and Afro | Reggaeton, salsa, cumbia, samba, Afro house, Afrobeats, amapiano and more |
| Phazite Live Band | Rock, punk, metal, funk, soul, reggae, blues, swing, country and folk |
| Phazite Retrowave | Retrowave (synthwave), chillsynth, vaporwave, darksynth and Italo disco |
| Phazite RnB | R&B, neo-soul and gospel, from the slow jam to new jack swing |
| Phazite Techno | Techno, from minimal, dub and Detroit to acid, industrial and hard |
| Phazite Textures | Any: rain, sea, birds, streets, rooms and machines, and foley |
| Phazite Trance | Trance, from progressive and uplifting to goa, psytrance and hard |
| Phazite Trap | Trap, drill, phonk, plugg and rage |

The folders in a pack for a style are the same in each: Drums, Bass, Chords, Vocals, FX, Textures and Loops. Loops with
the same name go together, such as the drums, bass and chords of "House Deep". Next to each loop that plays notes is a
MIDI file of them: drag that in to play them with an instrument of your own.

**Instruments** come after them, for the Sampler. Phazite Basses, Phazite Drum Kits and Phazite Guitars are recordings of
real ones, as Phazite Grand Piano is. Other people made the rest: an upright piano, a classical guitar, an electric
guitar, two basses, a double bass, bowed strings played as a synth, and a guitar banjo. Phazite lists only the
instruments of a pack that play right in its Sampler, and a pack's note says what it leaves out.

Each row says what the pack is, who made it, its license (**CC0 1.0**, click it to read it) and how large its download
is, and has the same one button as a plug-in's row: **Install**, **Cancel (n%)** while it downloads, **Cancel
(Installing...)** while it unpacks, **Remove**, or **Update** when the list has a newer version.

- **An installed pack shows under Sounds** as a folder named after it, and search finds what is in it.
- **A pack of instruments** shows its instruments, which Instruments lists too; its recordings never show. Its other SFZ
  files (parts of its instruments, or mappings that don't play right in Phazite) are in its folder, as files, but not
  under Instruments nor in search. A project or preset that plays one of its instruments names it by the pack, so it
  plays on any computer where the pack is installed, and the Project view offers the download where it isn't.
- **Each is checked byte for byte** against the list before anything of it is installed, and Phazite takes only the
  pack's own files from the download, never a program. A pack downloaded in a browser installs with **Install from a
  File...**, beside **Open Its Page** once a download failed.
- **Remove** sends the pack's folder to the recycle bin. While the open project plays the pack, Remove says so and
  leaves it: close the project, or take the pack's instruments out of it, first. Another program that has its files
  open keeps it in use the same way. Phazite deletes nothing of a pack itself, but on Windows the recycle bin deletes,
  without asking, a folder too large for it.
- **Keep your own sounds outside `Documents\Phazite\Packs`:** a folder there with a pack's name that Phazite didn't
  install goes to the recycle bin as that pack is installed in its place.
- **If the recycle bin won't take the version before an update,** the new version is installed and its files stay whole
  in `Documents\Phazite\Packs (work)`, which the pack's row names, and which the browser never shows.

## Plug-ins

**Scan for Plug-ins**, in the menu of the gear at the bottom left, finds your VST®3 plug-ins. They then show under
Instruments and Effects, in the **+ Instrument** and **+ Effect** menus and in the plug-in picker.

- **Each plug-in plays in a helper process of its own,** so a plug-in that crashes or hangs can't take Phazite down. A
  crashed plug-in's slot reads "*name* - Crashed" and plays nothing (an effect's sound fades out); click the slot,
  or choose **Reload** in its menu, to open it again as it was. One that didn't load (its helper didn't start, or it took too long) reads
  "*name* - Didn't Load", says why when you point at it, and reloads the same way. The Project view lists both too
  ([The window](window.md#the-left-panel)).
- **A plug-in loads in the background,** as you add it, as Undo brings it back and as it reloads: its slot reads
  "*name* - Loading" until it has, and it is silent meanwhile. Phazite never waits for it; you can go on working.
- **A plug-in's window** opens from its slot's menu (**Open Window**) or its window button in the Devices view. Its
  **Plug-in** menu has **Save Preset...**, **Load Preset**, and **Send All Keys to the Plug-in**, for a plug-in that
  needs the keys Phazite otherwise keeps for itself (play and stop, and the computer keyboard).
- A plug-in that isn't installed on this computer stays in the song, silent, until a scan finds it.

[Troubleshooting](troubleshooting.md) says what to do when a plug-in is missing or keeps crashing.

## Get more plug-ins

**Get More Plug-ins and Sound Packs...**, the last row of Instruments and of Effects (or the gear's menu at the bottom
left, or the command search), lists free plug-ins under open licences, made by other people, that Phazite can install
for you: synths, a drum and sample slicer, reverbs, a
mastering chain, compressors and more, by category, with a field to filter them. Each row says what the plug-in is, who
makes it, its licence (click it to read the licence), how large its download is, and anything to know (JS80P needs a
processor with AVX, say). The buttons over the list show all of it, the instruments, the effects or the tools alone, or
the sound packs ([More sound packs](#more-sound-packs)).

| The row's button says | Clicking it |
|---|---|
| **Install** | Downloads it and installs it for Phazite |
| **Cancel (n%)** | Stops the download; nothing is installed |
| **Remove** | Sends it to the recycle bin; Phazite forgets it |
| **Update** | Installs the version the list has in place of yours |
| **Open Its Page** | Opens its maker's page, whose installer installs it (and Scan for Plug-ins then finds it) |

- **Phazite downloads each from its maker's release on GitHub,** and installs it only if the download is exactly the file
  listed, byte for byte. It takes only the plug-in and its licence's text from the download, never a program or an
  installer. It runs no installer; a plug-in's own code is loaded only in Phazite's helper, as every plug-in's is.
- **Installed plug-ins go in `Documents\Phazite\Plug-ins`,** each in a folder of its own, and show under Instruments or
  Effects at once, with no scan. Scan for Plug-ins always looks in that folder too.
- **If the recycle bin won't take a plug-in you remove,** its files stay whole in `Documents\Phazite\Plug-ins (work)`,
  where no scan looks, and the row says so.
- **A plug-in whose files are open can't be removed or updated** (on Windows): a project that uses it, or another program,
  a window on its folder say. The row says so: close them and try again.
- **Nothing is asked of the internet until you click Install.** Without a connection the row says why the download
  didn't arrive.
- These are other people's programs, under their own licences: Phazite offers them, it doesn't include them.

VST is a registered trademark of Steinberg Media Technologies GmbH.

## Not yet

- Sounds known by listening to them (type, tempo, key), and Show Similar: planned.
- Loops previewed in the song's key, and tempo found for loops whose names don't give one: planned.
- Previews through the selected track's devices: planned (Swap does it for a pad or a device).
- Swap for a plug-in's presets, for wavetables, and for a pad's layers after the first: planned. Swap for SFZ
  instruments: not yet.
- Generated sounds as loud as the kit they join, and a drum synth to play them on: planned after version 1.
- Ratings and sample maps: not planned; favorites and collections cover them.
