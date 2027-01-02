# The mixer

*Design section 8.*

The mixer shows every channel of the song side by side: a strip for each track and folder, and the master.
It is for routing, for mixing, and for seeing what matters in every channel's sound at once. The Devices view and the
[inspector](window.md#inspector) have the detail of one.

## Status

| Feature | State | Note |
| --- | --- | --- |
| A strip for every track and folder, and the master | Built | |
| What comes into a channel, on a line under its name | Built | Its instrument, an audio input, other tracks |
| Effects as a list with switches, moved by dragging | Built | Within a channel; not from one channel to another |
| Where the sound goes as one list: the sends in use, then the output | Built | Each send before or after the fader |
| Sends from any track or bus to any other, made in one step from either end | Built | |
| One kind of track, which can take in others as well as play its own sound | Built | There is no return track |
| Output to the master, a bus, any track, or none | Built | |
| Output to several channels at once | Declined | One output per channel; sends do the rest |
| Folders as buses, or plain | Built | |
| One switch for mute and solo | Built | |
| Fader over its meter, every one level with the master's, which has the numbers | Built | |
| CPU bar on each strip | Removed | The status bar's CPU names the tracks that take the most |
| Routing outlined from the selection | Built | |
| Routing view with cables | Declined | Routing is set on the strips |
| Sidechain picker inside the device; Duck Under | Built | |
| Constant-power pan | Built | |
| Loudness meter on the master (LUFS, true peak) | Built | |
| Check Mix: likely problems of the mix, at their bars | Built | |

## Where it is

The mixer is a view of the upper panel, beside the playlist (F9), with the lower panel under it
([window.md](window.md)). A click on a device's name in a strip shows the device in the lower panel's Devices view; a
plug-in's own window opens too.

## Channels

- One strip per track, in the playlist's order and colours.
- A folder is a strip of its own, with its tracks after it.
- A track that takes in others, such as a reverb several share, stands in the playlist's order like the rest. After the last
  strip, a dashed column adds a track.
- The master is on the right, as wide as a track's strip.
- A click on a folder's "3 tracks" folds its tracks away, here and in the playlist.
- Each strip, the master's too, is a plate within the mixer's card, its corners nested in the card's: the card's corner
  less the strip's gap from the card's edge, never less than a control's (10 px in Porcelain, 2 px in Slate, cut as its
  shapes are, and Classic's 4 px; [window.md](window.md)).
- The mixer has no toolbar or row of its own.
- A track selected elsewhere, or by a key or a command, comes whole into view, as its row does in the playlist; where the
  mixer is out of sight, as soon as its tab or its panel shows. A press on a strip scrolls nothing: it is under the pointer.
- The strips scroll sideways. Only the channels in view have strips, and one more at either end, which the Tab key
  goes on to and scrolls into view, as a list shows a window of its rows: a song of hundreds of tracks costs the
  mixer what a dozen do. A strip stays while it is in use (a fader dragged, a value typed) as the mixer scrolls; a
  jump makes what part of a frame can bear, and the rest over the next turns of the message loop. A
  screen reader hears the strips in view, and from the channels' view how many channels there are and which show.

## A strip, top to bottom

What is on a strip passes one test: does it help to see this on every channel at once? What doesn't pass is in the Devices
view, in the inspector or in a menu (the owner, 2026-12-22). A strip then reads as the sound goes, in one column of rows
beside its fader.

1. **The name,** across the whole strip, under the track's colour as its mark ([playlist.md](playlist.md)), with the
   track's switch at its right end and, while the track is armed, its arm switch. A frozen track has the snowflake there,
   as its header and the inspector have; a click plays it live again.
2. **What comes in,** on a line under the name: the track's instrument, the audio input it records, "Audio" for a track of
   sounds, "Pad of Beat" for a drum pad's own track, "From 2 tracks" for one that only takes in others ("Synth + 1 in" where
   it plays an instrument too), or "3 tracks" for a folder; "+ Input" while nothing comes in. A click opens the menu of what
   can: an instrument, an audio input or another track, each a list of its own. A track with notes and no instrument asks
   for one ("+ Instrument", tinted). At the line's right end is the highest peak since the song started playing; a click on
   it starts again.
3. **The effects,** each a row with its name and its switch: the list of the chain, whose controls the Devices view has.
   A row shows what a list can that the Devices view can't show of every track at once: how far a device turns the sound
   down, as a line along its foot; an EQ's or a filter's curve; and, along its left edge, the colour of the track its
   sidechain listens to.
4. **Where the sound goes,** at the foot, as one list: a row for each send in use, with an arrow in its target's colour,
   the target's name and the send's level, and under them the output's, "→ Master", a bus or a track, or "No Output". The
   list reads as one because the output is one more place the sound goes.
5. **The fader over its meter,** one slim bar down the right side, from under the name to the foot. Every fader stands
   level with the master's, which alone has the numbers; while one is held, a line runs from it to them, its level beside the
   thumb.
6. **The pan and the volume,** along the foot: a slider filled from its middle, L and R at its ends, and the volume's
   number, which a click types over.

What can be added shows only on the strip in use, the selected one or the one under the pointer or with the keyboard's
focus: "+ Effect" after the effects, "+" beside the output for a send, and the arm switch of a track that records (not
of one that only takes in others: [recording.md](recording.md)). So the strips at rest show only what the song has.

| Gesture | Does |
| --- | --- |
| Click a strip, the master's too | Selects its channel |
| Click an effect's name | Shows it in the Devices view |
| Ctrl+click, Shift+click an effect's name | Selects it with others |
| Right-click an effect's name, or the instrument's on the input's line | Opens the device's menu |
| Right-click a bus's "3 tracks" | Opens the menu of what else comes in: every other track and bus |
| Drag an effect's name up or down | Moves it in the chain, here or in the Devices view's column; a line shows where it goes |
| Drag a send sideways | Sets its level; a click types one |
| Right-click a send | Offers to take it before the fader, and to remove it |
| "+" beside the output | Offers a new track, a new track with an effect, then every other track and bus, those sent to already first (one whose sound would come back greyed, with why) |
| Click the output | Offers the master, the buses, then under Tracks every track (one whose sound would come back greyed, with why), New Bus from the Selected Tracks, and No Output |
| Drop a device or a preset from the browser | Adds it to the channel |

Choosing a bus in the output's menu moves the track or bus into that folder, as the playlist then shows it. Choosing a
track plays the channel's sound into it from where the channel is ([Into a track, or nowhere](#into-a-track-or-nowhere)).

What the strips had and why it went:

- The bar of how much of the CPU a strip's devices take: the status bar's CPU names the tracks that take the most, when
  that is the question.
- The folder's Bus switch: set once, so it is Mix as a Bus in the inspector and in the folder's right-click menu.
- Pre and Post on every send: in the send's menu, and said after its name only where it is before the fader.
- A knob for every reverb and delay on every strip, off until turned: most were off, and nothing said they were sends.
- The instrument's slot: a line under the name says what comes in, for every kind of channel alike.

### The fader, its scale and the meter

- Every volume fader shows and takes decibels. Its travel follows one curve: a position from 0 to 1 is
  20 ln(position) + 6 dB, which puts 0 dB at about 74 % of the travel and +6 dB at the top; the bottom is silence.
- Beside each fader are marks at +6, 0, -6, -12, -18, -24 and -36 dB, where the fader puts them, 0 dB's the longest.
  Their numbers stand on the master's alone, as every fader is level with it.
- The meter reads on the same scale: it shows each level where the fader's thumb would be at that level, so a sound at
  -12 dB lights it up to the scale's -12, wherever the fader is. The fader sets a gain and the meter shows the level
  after it.
- Volume automation lanes draw the fader's position.
- A value can be typed into a fader or a knob, and a double-click resets it ([devices.md](devices.md)).

### Pan

Constant power, with the sound at its level in the middle: panned hard to a side, that side is 3 dB louder and the
other silent, so a sound keeps its loudness wherever it is panned. A stereo track's pan works the same way on its two
sides, as a balance.

## Mute and solo

One small switch in a track's playlist header, its mixer strip and the inspector, drawn as every on/off switch is: the
power symbol on a small key (the owner, 2026-12-20; [window.md](window.md), "One on/off switch").

| Gesture | Does |
| --- | --- |
| Click | Mutes the track (its key goes out); again plays it |
| Right-click | Solos the track alone; again ends the solo |
| Ctrl+right-click | Solos it along with the tracks soloed already |

- Lit green, the track plays. A soloed track's key is lit in the solo colour and ringed in it, so that soloed differs
  from playing by more than hue (green and yellow are the pair deuteranopes confuse); muted and soloed, the key is out
  and ringed. A track that other tracks' solos silence shows its key out and its symbol faint. On and off differ in
  brightness, not by hue alone, so that "is this track muted?" reads for those who see red and green alike; nothing on
  a key glows, and the playing green is calmed, so that a column of tracks all playing reads calm and the one muted
  stands out as a gap. The solo colour, the rare exception, keeps its full strength, as warning signs do. The colours'
  rule and the key's size are [window.md](window.md)'s, "One on/off switch".
- Mute silences the track's output only, fading over 5 ms: its sends before the fader go on, its sends after the
  fader are silent with it, and its instrument and effects play on underneath, as in Ableton Live and most DAWs, so
  that a note it holds, a reverb's tail and a delay's echoes are heard at once when it is heard again. A muted track
  still feeds a sidechain that listens to it ([devices.md](devices.md)).
- A track that another track's solo silences sends nothing, before the fader or after, but to a channel that is soloed; it
  plays on underneath too.
- Muting a bus silences its output only: its tracks go on playing into it while something still listens to it (a
  sidechain keyed from it, or a send of it before its fader), and what else they send, after their faders, is silent
  with the bus. A track others play into mutes the same way: what plays into it is silent with it.
- A muted track still costs its CPU live: Freeze is what frees it (Bounce in Place freezes the original it mutes).
  A render (an export, a stem, a freeze, a bounce) leaves out what it can't hear, so a muted track that feeds nothing
  heard costs it nothing.
- A solo never changes the mute switches.
- **One rule says what a solo leaves heard,** the same for every channel, by outputs and by sends alike, and what plays and
  the faint lights both follow it (`KeptBySolos`, `src/song/base/internal/TracksValue.h`):
  - A soloed channel, what a soloed folder holds, and what plays into a soloed channel by its output play whole. So soloing
    a folder solos its tracks, and soloing Fed, which Lead plays into, keeps Lead heard.
  - Every channel their sound goes into, by an output or a send, however many steps on, is heard too, but only as it
    carries them: what comes into it plays, its own sound (its instrument, its clips, its drum pad, its live input) is cut.
    Solo Lead, which plays into Fed and sends to Reverb, and you hear Lead alone, through Fed's effects and fader and
    through the reverb, Fed's own instrument and clips silent. Its strip shows it as a bus holding a soloed track does:
    neither ringed nor faint. The cut is made ahead of what comes in, with the mute's 5 ms fade, and the instrument plays
    on underneath, as a muted track's does, so its notes and tails are there when the solo ends.
  - A soloed channel hears everything that comes into it, by sends as by outputs: a track that only the solo silences still
    sends to it, and so does what comes into that track from further away. Solo Reverb, and you hear the reverb of all that
    sends to it, and nothing else.
  - Every other channel is silent, a reverb's track too when nothing soloed goes into it. No kind of track is safe from a
    solo: a reverb stays audible because the soloed track's sound goes through it.
- While a carrier's own sound is cut, everything after the cut hears only what comes in: its sends, before the fader
  and after, a sidechain keyed from it, its meter and its modulators.
- Neither mute nor solo is an undo step.
- Mute Track and Solo Track are commands too, in the track's right-click menu and the Edit menu, for the keyboard and
  screen readers. Ableton Live's keymap gives Solo Track the S key.

## Sends

- **A send goes from any track or bus to any other,** one at most to each: a reverb several tracks share, a guitar's amp a
  synth plays through too, a bus. A track that others send to is a track like the rest, in its place in the song, which can
  have an instrument and clips of its own as well and then plays both.
- **A send gives a copy.** The track still goes to its own output, and what it sends to plays alongside it. To run several
  tracks' whole sound through one effect, they go into a bus instead. The tooltips of "+" and of the output say so.
- **It is made in one step from either end.** From the channel that sends, "+" beside its output offers a new track, a new
  track with an effect (named after it, the effect at 100 % so that it gives only its wet sound), and every channel it can
  go to. From the one that takes in, the input's menu lists every other channel, a track's under Another Track, those that
  come in ticked; a ticked one chosen again takes its send away. A new track goes last. How much goes is set on the
  sender alone.
- A new send is at -6 dB, after the fader. **Before the Fader,** in its right-click menu, takes the sound before it.
- A bus sends as a track does: its sends are copied with it and go with it. A send goes with the channel it goes to, and
  with a bus made plain.
- A send reads and takes decibels on the fader's curve, and is automated and modulated as a fader is: its lane and its
  track's modulators and macros move it along that travel while the song plays, and its row shows where they put it
  ([automation-and-modulation.md](automation-and-modulation.md)).
- A send whose sound would come back through sends, outputs and buses is never made (a loop, which the engine can't play):
  the menus grey it, with why. One that comes back only through a sidechain is made, and the sidechain goes (below).

## Folders are buses

- Every new folder mixes its tracks through its own effects, fader and meter.
- **Mix as a Bus,** in the folder's right-click menu and in the inspector, can make it plain: a plain folder has no
  sound of its own, and its fader only scales its tracks' volumes. It is one command for all the folders selected.
- A plain folder becomes a bus again when it gets an effect, and a folder whose switch is off turns plain again when
  its last effect goes. While a bus holds an effect, Mix as a Bus can't be switched off.
- New Bus from the Selected Tracks, in the output's menu, puts the selected tracks into a new folder, which they play into:
  an output of theirs into a track, or none, goes in the same undo step.
- Made plain, a folder loses its sends and the sends to it, and a track elsewhere whose output it was goes where it is, in
  the same undo step.

## Into a track, or nowhere

- A track or a bus can play into any track: its output names the track, and it stays where it is in the playlist. The track
  adds what comes in, by an output or a send, to its own sound before its effects, so its effects, fader and sends take
  both; its own sound waits for what comes in late (delay compensation), the same on one thread or many. A plug-in
  instrument on it plays its notes first, from silence, and the track adds what comes in after it.
- **No Output,** last in the output's menu, plays the channel nowhere of its own: it is heard only through its sends (a
  parallel chain whose dry sound isn't wanted, a voice heard through its reverb alone). It stays where it is in its folder,
  and out of the bus; its meter, its sends before and after the fader, its mute and solo and what listens to it through a
  sidechain work as ever.
- **No choice makes sound come back to where it began,** through outputs, buses, sends and drum pads' tracks: the menus grey
  such a channel, with why ("its sound goes into Lead"). A change elsewhere that would close a loop (a reverb's track moved
  into the bus that sends to it) takes away the output, or else the send, that closes it, in the same undo step, and a
  sidechain that a new output makes a loop goes, as others do (below). A project that opens with a loop, and a merge or a
  restored version that makes one, lets go by the same rule, the same on every computer: first a drum pad's own track whose
  sound comes back to its sampler through folders and pads alone, which no edit makes, plays its pad no more; then the first
  output in the song's order that leads back to its channel goes, until none does; then each send, in that order, that would
  with those before it.
- In a merge an output is one thing, wherever it goes: changed on both branches, it is one clash, with No Output among its
  choices.
- Deleting a track sends what played into it where it is, and takes the sends to it along. Duplicate keeps a track's
  output; a copy made together with the track it plays into, or sends to, plays into and sends to that track's copy. A
  track preset leaves the output out. Bounce in Place gives the new track the original's output, and a drum pad given
  a track of its own takes its sampler's track's output as it is made (a later change of that output doesn't move the
  pad's track), with its sends where that track has no output, so that the pad goes on being heard where it was.
- Freeze and Bounce in Place refuse a track others play into or send to, saying which: what comes in would be frozen into
  it. An export's stem of such a track is all that comes into it with its own sound, as a bus's stem is; one in a bus (or
  playing into another track) has no stem of its own, and is in the stem of the channel its sound reaches the master
  through, with all that plays into it. A channel that plays into another, or nowhere, has none either.

## The selected strip, and what it is linked to

The selected strip stands lighter than the others, with everything on it, under a taller mark of its colour, and the
track's header in the playlist stands lighter the same way. The strip of the track whose devices the lower panel shows
without its being selected stands half as far out. In the light themes, whose surfaces are near white already, such a
strip has an edge too. No outline marks it: an outline means the keyboard's focus or, on a strip, what is linked to the
selected one.

Selecting a channel outlines the channels it feeds (those it sends to, the bus or track it plays into), the ones that feed
it, and those its sidechains link it to, either way round: a kick outlines the bass that ducks under it, and the
bass the kick. There is no routing view and there are no cables.

## Sidechain

A device with a sidechain input (Phazite's compressor, its multiband, its vocoder, or a plug-in) has one place to
choose what it listens to, inside the device:

- one of Phazite's own devices has a drop-down in its editor, labelled **Sidechain** where a label stands beside it
  ([devices.md](devices.md));
- a plug-in has it at the right end of its window's header, by its Plug-in menu, and above its knobs on its panel in
  the Devices view.

The picker shows the source's colour and name, or a hollow dot and None while the device listens to the sound passing
through it.

- Its menu lists None and every other track in the song's order, each with its colour. The source can be a track or a bus.
- A source that would make a loop (one whose sound comes from the device's own track) is greyed, with why. A plain
  folder is greyed too, with why.
- Choosing a source turns the sidechain on, in one undo step. There is no switch of its own and no routing to set up.
- A change that would make a sidechain a loop (a track moved into the bus it listens to, a send to or an output into the
  track it listens to), deleting the source, or making a source folder plain turns that sidechain off in the same undo step.
- In the mixer, a slot whose device listens to a track has a stripe of that track's colour down its left, and its
  tooltip names the track. A container's slot has the stripe of the first of its devices that listens to a track.
- A device in a container has a sidechain as one on its channel has: the same picker, the same loops refused, kept
  through Group, Ungroup, a move to another chain and a chain duplicated, as it stays on its channel (roadmap S7.4).
- What the device listens to is lined up with its own sound, in a container's chain too, however late that chain is
  against its container's others. A source that comes later than the device's own sound (a
  kick through a linear-phase EQ, 85 ms late) can't be heard earlier, so the device's track waits for it, and comes
  out as much later, which the rest of the song is lined up with: a duck stays on its kick whatever is on the kick's
  track. An instrument with a sidechain doesn't wait (it plays notes), nor does a device that is off
  ([engine.md](engine.md)).

**Duck Under,** in a track's right-click menu, does "kick ducks bass" in one step ("Duck Bass Under Kick"): it adds
Phazite's compressor after the track's effects, in its Duck mode, listening to the other track.

Choosing a source for Phazite's compressor still as it was made (but for its mode) puts it in its Duck mode in the same
undo step, set up to pump under a kick: from -14 dB, 14 dB down, in 1 ms, held 120 ms, and back over 80 ms. When the
source plays a drum sampler, the compressor hears only the kick's body, from 60 to 150 Hz, so that the snare, clap and
hats on the same track do not move it. A compressor set its own way keeps its mode: compressing, it is then a keyed
compressor, its curve worked by the source's level. While it shapes transients (its Transient mode), it hears its own
sound, and the mixer does not link the two channels.

## The master

Its strip is laid out as a track's: its effects, its fader and its volume's number in the same places, with the fader
scale's numbers. Where a track has its output, it has the loudness: the integrated loudness in LUFS, large, then the
short-term and momentary loudness and the true peak. A click on them starts the integrated loudness and the true peak
again. The engine measures it by EBU R128 on the audio thread, the true peak by ITU-R BS.1770's filter. It measures the
master's effects, before the master volume.

## Check Mix

Check Mix (File menu, the command search, and the Mix Check view's button) lists what is likely wrong in a mix, in plain
words, at the bars where it is. It changes nothing in the song, and no trained model is in it: each problem is a rule with
a threshold, named with its reason in `src/player/mixer/internal/MixCheck.h`. Where in doubt, each lets a mix pass, as a
check that cries wolf is not run twice. The thresholds are tuned on the three example songs, whose mixes were approved by
ear: it finds nothing in them, each held to the loudness it is meant for, and finds what a test then spoils them with: a bass
8 dB up, a beat 15 dB down, a guitar doubled, a record's crackle 20 dB down, a bass whose sides cancel, a lead 40 dB down
(`tests/ExampleSongTests.cpp`, each night).

**How it listens.** It stops the song and renders it once, off the audio thread as an export does, with its progress and
Cancel. It hears the mix, and beside it each track as it leaves its fader. Each bar is cut into windows of at most 0.1 s, and
only a few numbers of each window are kept, never the sound, so that a long song of many tracks fits in memory. Windows end
at bar lines, so that a problem is at a bar, not across two. A song of 14 tracks and four minutes takes 24 s on a PC with 8
cores (2027-01-02).

**Each track is judged as the mix has it,** past the buses it goes through and the master's effects: a bass that its bus ducks
under the kick, cuts or makes mono is heard so. A bus plays its tracks' sounds together, so what it does to one of them is
told from what it does to all: the check hears what comes into it and what leaves it, and in each window and band the track
is turned as the whole was, its middle and its sides each by themselves (`engine::hearThrough()`). Sides that a reverb or a
chorus makes are shared out among the tracks. That is exact for a fader, and near for an EQ, a compressor or a saturator.

| Problem | Found where |
| --- | --- |
| Clipping | A sample of the mix passes 0 dBFS by 0.05 dB. Names the track that peaks highest there |
| True peak | The mix passes -1 dBTP (EBU R 128's ceiling) without clipping |
| Loudness | The whole mix is outside the target chosen |
| Loudness range | Over 20 LU; or under 1 LU, in a song of a minute or more: a loud part of a song has that by itself |
| Mono | Above 120 Hz, a track loses 6 dB or more when its sides are added up, or the mix 4.5 dB, in a section (8 bars at a time in a song without sections). Sides with nothing in common lose 3 dB, which is a wide sound and no problem |
| Lows out of phase | Two tracks' lows together lose 3 dB or more of what they have apart |
| Crowded lows | Below 120 Hz, 60 % of what one track holds sounds while another is as loud, within 3 dB, or louder, for three bars running and over them together. Both are within 6 dB of the loudest there while they sound; or the one covered plays little else, its lows 70 % of what leaves its fader, as a kick turned far down. Not panned apart. The 5 pairs over the most bars |
| Crowded mids | In a band between 120 Hz and 2 kHz, 60 % of what one track holds sounds while another is within 3 dB of it, for six bars running, as two layers of a break meet for less. Each is a quarter of the band or more, and the band a tenth of the mix. Only in the same place: not panned apart, nor one wide and one in the middle. The 5 pairs over the most bars |
| Harshness | 2 to 5 kHz as strong as everything from 120 Hz up to it, for three bars running: the top of a riser is that for one |
| Wide bass | Below 120 Hz, a track loses 6 dB or more when its sides are added up, or the mix does, for three bars running. A wide, slow chorus on a sub costs it 2 or 3, and more in a bar or two |
| Silent track, silent mix | A track's clips play, or the whole mix does, and its peak never passes -70 dBFS |
| Far quieter track | 30 LU under the tracks together where it is loudest, and over 20 dB under them at its own pitches too, where a record's crackle is heard |

**The kick and the bass** are found by what they play, not by their names: any two tracks that sound below 120 Hz, in the
bars whose lows are within 10 dB of the song's loudest, and a tenth of everything in them or more. A track named "808" may be
either, and one named "Track 3" may be a kick. The two are held against each other window by window, as a kick and a bass that
is ducked under it are as loud as each other over a bar, and hardly meet. In the lows the louder one counts too, as a kick's
hits drown in a bass turned up; in the mids it doesn't, as a sound covered in one octave is heard by its others.

**Left out on purpose:** a muted track, one a solo silences, or one with no output, heard only through its sends; the silence
of a track others listen to through a sidechain (a ghost kick), of one that sends before its fader, of a drum pad's own track
and of a drum sampler whose pads have tracks of their own; what a bass loses in mono above 120 Hz, which its wide lows say
already; and a track against the one it plays through. Two tracks are named once for the same bars: for lows that cancel,
then for lows they crowd, then for the mids.

**The target** is chosen in the view and kept in the settings: Streaming (-14 LUFS, within 2, what Spotify turns songs to),
Broadcast (-23, within 1, EBU R 128), Loud release or club (-9, within 2, which no standard sets), or none. It is apart from
Export's, as a mix is checked for one place while its export is made for another. Another target holds the results
against it at once, without another check.

**The results** show in the Mix Check view of the left panel ([window.md](window.md#left-panel)), beside the song they are
about: the mix's loudness, range and true peak, then a row for each problem with its tracks, its bars and one line on why it
might matter. **Show Me** selects the tracks and the bars, puts the playhead at their start and shows the playlist there.
**Dismiss** hides the problem on those tracks, in later checks too, until the project is closed; the view says how many are
dismissed and brings them back. A clean song says so. Once the song sounds otherwise, the view says that it has changed since
the check; the results stay, to be worked through. A track renamed, colored, armed or frozen sounds as it did. While a take
is recorded, Show Me waits: the playhead and the selected track are the take's.

An AI reads the same results ([ai.md](ai.md#what-an-ai-can-do-and-where-it-goes)).

## Decisions

- Check Mix's results are in the left panel, not a dialog, as Show Me goes to a place in the song and the list has to stay
  for the next one.
- A dismissal is not saved with the project: it is one listener's opinion of one mix, and the song may change under it.
- A strip shows what is worth seeing on every channel at once, and nothing else (2026-12-22): the mixer sums up every
  track, the Devices view and the inspector have the detail of one. It had grown to hold everything a channel has, so that
  the few things that differ between channels were hard to find among those that don't.
- Strips, not rows: a fader's travel needs height, levels compare best side by side on one scale, and every DAW compared
  lays its mixer out so.
- What comes in is at the top and where it goes at the foot, sends and output in one list, so that a strip reads from top to
  bottom as the sound goes, and routing needs no cables.
- A send shows only once it is used. A row of knobs, most of them off, took a third of the strip and didn't say what it was.
- The fader and the meter share one bar, and the numbers are the master's: they said the same on every strip.
- Selected is lighter, not washed in the track's colour: the wash measured as little as 1.15 to 1 against the strips beside
  it, and its colour says which track, not that it is selected.
- What comes in names the instrument apart from the effects, and asks for one, so that a track with notes is never given an
  effect where it needs an instrument.
- The instrument has no on/off switch: it would be a second way to mute the track, and Freeze already frees its CPU.
- Effects are rows without knobs: the strip lists the chain, and the Devices view controls it.
- A folder is a bus by default, as group tracks are in Ableton Live and Bitwig.
- One switch for mute and solo, click and right-click, in place of separate M and S buttons; a solo never changes the
  mute switches, so that earlier mutes are not lost.
- Routing is set on the strips and shown from the selection; the routing view with cables was removed, because every
  DAW compared puts everyday routing on the strip.
- A sidechain is chosen inside the device, in one step, under the word Sidechain; "Key" reads as the musical key.
- One output per channel, to the master, a bus or any track, or none; sending one channel to several is done with sends.
- One kind of track, and no return: a return was one more thing to know and to make first, and what it did a track does. It
  is what comes into a track that says what it is.
- A connection is one thing with two ends, made from either and shown at both, so that nothing has to be set up as a sender
  first.
- Faders work in decibels on one curve, with 0 dB at about three quarters of the travel, and the meter reads on the
  fader's scale.
- Pan is constant power with 0 dB in the middle, as Ableton Live's and Logic Pro's default.

## Not built

- A routing view with cables: Declined.
- An output to several channels at once: Declined; sends do it.

## In the code

- `src/ui/mixer/MixerView.h`, `ChannelStrip.h`, `MasterStrip.h`; the rows a strip and the inspector share, `StripRows.h`
  and `DeviceSlots.h`; the menus of what comes in, of a send and of the output, `RoutingMenus.h`; `StripParts.h`.
- `src/ui/mixer/DevicesView.h`: the Devices view the slots open.
- `src/ui/components/Controls.h` (`ui::MeterFader`, `ui::FaderScale`, `ui::LevelMeter`, `ui::Fader`), `TrackSwitch.h`,
  `ArmButton.h`.
- `src/ui/devices/SidechainMenus.h`: the sidechain picker.
- `src/song/mixer/MixerModel.h`: the mixer by IDs (channels, volume and pan handles, sends, outputs, sidechains,
  `duckUnder()`), `SidechainChoice.h`.
- `src/player/mixer/PlayedLevels.h`: what its meters show (levels as `LevelSource.h`'s, loudness, `getCpuLoad()`, delay
  compensation).
- `src/song/mixer/internal/Mixer.h`, `Buses.h`, `Sidechain.h`, `SoundLoops.h`: the song's side.
- `src/engine/nodes/Channel.h` (fader curve, pan, mute, meter), `Strip.h`, `LoudnessMeter.h`.
- Check Mix: `src/engine/analysis/MixMeter.h` (what is measured), `src/player/mixer/MixCheckModel.h`,
  `internal/MixCheck.h` (the rules and their thresholds), `src/ui/mixer/MixCheckView.h`.
