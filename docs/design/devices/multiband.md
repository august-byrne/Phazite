# Multiband

*Design section 9.*

Three-band dynamics with a master band after them, laid out and working as FL Studio's Maximus does: each band has a
compressor whose curve is drawn, a saturation and a stereo control. It compresses, expands, limits or gates each part
of the spectrum by its own curve, and can duck single bands under another track.

## Parameters

There are four bands: Low, Mid, High and Master. A band's parameters are named with its band ("Low Attack", "Master
Output").

### Bands (the split)

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Low Cut | 10 to 500 Hz | 20 Hz | A 12 dB per octave low cut before the split. |
| Low Frequency | 20 Hz to 2 kHz | 120 Hz | The crossover between the low and mid bands. Labelled Low/Mid. |
| High Frequency | 500 Hz to 20 kHz | 5 kHz | The crossover between the mid and high bands; never below the low one. Labelled Mid/High. |
| Low Slope, High Slope | 12 dB, 24 dB | 24 dB | Each crossover's steepness, per octave. |
| Look-Ahead | 0 to 5 ms | 2 ms | How far the low, mid and high bands' compressors look ahead, one time for all three. |
| Band Mix | 0 to 100 % | 100 % | How much of what goes to the master band is the three bands, against the sound as it came in. |
| Low, Mid, High Mute | Off, On | Off | A muted band plays nothing; the others play as they did. A muted mid band silences a low or high band set to Bypass with it, which it covers. The band's key: a click. The master has no mute (Bypass, and the device's own switch, take it out). |
| Low, Mid, High Solo | Off, On | Off | Only the soloed bands play, and the master band after them; a muted band stays silent. The band's key: a right-click. The master has no solo. A low or high band on Bypass has no room of its own (the mid band plays it), so its mute and solo change nothing heard: its key is faint and still and says why, and both apply again when its Mode changes back. The mid band plays its own sound in every mode, so its solo counts on Bypass too. |
| Master Hears Mid | Off, On | Off | The master's compressor hears the mid band in place of what it plays, to duck, gate or de-ess the whole sound by its mids; the low and high bands' compressors are off meanwhile. It does this only while the master's mode is Compress and its Sidechain is off (then it hears the key); otherwise it does nothing, shown faint and still, and the low and high bands compress. Labelled Hears Mid. |

### Each band (Low, Mid, High and Master)

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Mode | Compress, No Compression, Bypass | Compress | Compress turns the band down (and up) by its curve (not named On, which the band's lit key beside it says). No Compression leaves out the compressor alone. Bypass on the mid band passes it as it came, untouched by its width, gains and compressor, and with it a low or high band set to Bypass; a low or high band set to Bypass joins the mid band, which covers its room and works on it with its own settings. Saved as `On`, `Comp Off` and `Off`. |
| Width | -100 to +100 % | 0 % | The band's stereo width: mono at -100 %, as it is at 0 %, twice as wide at +100 %. |
| Input | -24 to +24 dB | 0 dB | A gain into the band's compressor. |
| Output | -24 to +24 dB | 0 dB | A gain after it: the band's level, which the bands' picture draws and drags. The master's is the level of what comes out. |
| Attack | 0 to 500 ms | 10 ms; the master 2 ms | How fast the compressor grips. The master also looks ahead by its attack, up to 5 ms. |
| Release | 0 to 2000 ms | 0 ms | The first release, which speeds up and is done in its time. |
| Slow Release | 0 to 2000 ms | 100 ms | The second release, which slows into the gain. The two together make an S. |
| Hold | 0 to 1000 ms | 20 ms | How long the detector holds a peak, or the time it averages over. |
| Curve | 1 to 8 | 2 | How round the attack and the slow release are: the gain moves through this many smoothing stages, 1 the sharpest, 8 the roundest. |
| Release Curve | 1 to 8 | 3 | How the first release runs over its time: 1 evenly, higher numbers waiting longer and then finishing faster, 8 the most. |
| Detection | Peak, RMS | Peak | Whether the compressor hears each peak, held for the Hold time, or the average over it. |
| Drive | -100 to +100 % | 0 % | Drives the band into its saturation, which rounds it off into its Ceiling: softly below 0 %, more firmly above it; the further from 0 % either way, the lower the level it starts at, down to 24 dB under the ceiling. |
| Ceiling | -24 to +6 dB | 0 dB | The most the saturation lets out. It does nothing while Drive is 0 %. |
| Sidechain | Off, On | Off | The band's compressor hears the key in place of its own band. |
| Points | 2 to 8 | 3 | How many points the band's curve has. |
| Point 1 to 8 X, Y | 0 to 100 % | The default curve | Each point's place across (level in) and up (level out) the curve's axes, even in decibels: -60 dB at 0 % (out, silence), 0 dB at 83.3 %, +12.04 dB at 100 %. |
| Point 1 to 8 Tension | -100 to +100 % | 0 % | How the line to the point bends. |
| Point 1 to 8 Type | Single Curve, Double Curve, Hold, Stairs, Smooth Stairs | Single Curve | The shape of the line to the point. |

Every band's default curve is a limiter at 0 dB: level out equals level in up to 0 dB and stays there above it. So a
new Multiband changes nothing quieter than that.

### Sidechain

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Sidechain Low Cut | 20 to 500 Hz | 20 Hz | A 12 dB per octave low cut on the key. Labelled Low Cut. |
| Sidechain High Cut | 100 Hz to 20 kHz | 20 kHz (off) | A 24 dB per octave high cut on the key. Labelled High Cut. |

The Multiband has no Mix: Band Mix is its blend, before the master band, which still shapes what comes out. Its
runner blends nothing back in.

## How it works

The sound goes through the low cut and splits into three bands at two Linkwitz-Riley crossovers, which add back up
flat: at 24 dB per octave, two Butterworth sections each way; at 12 dB, one section each way with the high side
turned over. The bands of a crossover add up to the sound through an all-pass, so whatever meets them goes through
the same all-pass: the low band around the second crossover, and the sound as it came in, which Band Mix blends with
the bands, around both. They then meet in phase.

Each band goes through, in order: its width (a gain on its side signal), its Input gain, its compressor, its
Output gain and its saturation. The three bands, mixed with the delayed sound as it came in by Band Mix, go through the
master band's same chain.

**The compressors.** Each reads its gain from its curve, which is the [Compressor](compressor.md)'s: level out
against level in through up to eight points, on axes that are decibels, the same across and up, from -60 dB (out,
silence at the bottom; in, -60 dB and every level under it, which take the gain just over it) to +12.04 dB, where a
straight line is a ratio, so that it compresses or expands, downward or upward, limits or gates by its shape. The
detector hears the band's peak, the louder channel's, held for the Hold time, or its average over that time. The gain
goes down through as many one-pole stages as the Curve box says, the Attack shared among them. It comes back through
two releases: Release follows a power curve that speeds up and reaches the gain wanted as its time is up (Release
Curve sets the power), and Slow Release goes through the same stages as the attack, slowing into the gain.

**Look-ahead.** The low, mid and high bands look ahead by Look-Ahead and the master by its Attack, each up to 5 ms, by
delaying what the compressor hears less than the sound. A band can therefore be down as a peak arrives.

**Saturation.** Up to its threshold the sound passes as it is; past it, it rounds off into the Ceiling, as `tanh`
does (below 0 %) or by a cubic that reaches the ceiling flat (above 0 %). The curve plays at twice the sample rate by
its antiderivative (first-order antiderivative anti-aliasing: Parker, Zavalishin and Le Bivic, 2016), so that what it
adds doesn't fold back as aliasing; then a first-order all-pass makes its delay up to a whole 6 samples (it is 5.137 at
low frequencies). While any of the three bands saturates, all three and the sound mixed back in go that way, so that
they stay in step; while none does, they take a plain delay of the same length, which leaves a limited peak where it
is. As the first band's Drive leaves 0 %, the saturations play 256 samples from silence, for what their filters
start with to ring out, and then fade in over 1.5 ms; as the last returns to it, they fade out over 1.5 ms: nothing is
skipped or repeated. The master's saturation works the same way on its own.

**Latency.** Always the most the two look-aheads take, 10 ms, and the delay of the two saturations in a row, 12
samples, whatever the settings. The engine makes up for it on the other tracks. While Low Latency is on, the Multiband is left out of
what plays and the sound passes as it comes.

**Sidechain.** The key is the track the device's sidechain listens to, or what comes in when none is set (see
[Devices](../devices.md)), through the two cuts. A band whose Sidechain is on has its compressor hear the key in place
of its own band (the master's, in place of the mid band too), so that only the lows duck under a kick, say. A band's
Input gain does not drive the key. Nothing about the key changes the sound while no band's Sidechain is on.

Choosing a sidechain for a Multiband whose parameters are all still as it was made sets it up to duck its lows as the
preset Low Duck does, in the same undo step: the low band's Sidechain on, its curve a step that goes 11 dB down between
-18 and -14 dB, its Attack 3 ms, its Hold 30 ms and its Slow Release 80 ms, and the key's cuts at 60 and 100 Hz when the
key's track plays a Drum Sampler. Under each factory kit's kick at velocity 100 the lows go 11 dB down and are back
within 3 dB in 0.2 to 0.3 s, and no kit's snare, clap, hats or cymbals move them.

**Listen** plays the key, as the bands hear it through the cuts, in place of what comes out, as late as it and faded
over 5 ms, while its switch is on and the editor shows. It stops half a second after the editor last asked. It is not
a parameter and is not saved.

## Its editor

On the shared frame, as a Main and a More (see [Devices](../devices.md), "Device editors"): Main shows the selected
band's curve and Monitor, the device's most important pictures, over a table that compares the bands at a glance, as
Ableton's Multiband Dynamics shows them in rows; More opens one band whole, as FL Studio's Maximus does, with the bands
across the spectrum at its right end. Main shows whole in the default dock; at 1192 by 398 (the dock of a 1920 by 1080
window) and wider, More shows beside it, so that the curve and Monitor are at the left and the bands' picture at the right
end. Why (the owner, 2026-12-20, on the pictures of the round before, where the bands' picture took Main's width and the
curve and Monitor were squeezed into a column at More's right end): "The most important graphs of the multi[band] are the
ones currently on the right. Those should be on the left instead and the frequency cutoff graph should be on the right,
or under more if there is no space. It also doesn't need to expand much. Prioritize the compressor graph and the monitor
graph."

**The header**, on every view: the low cut and the two crossovers as value strips named Low Cut, Low/Mid and
Mid/High, the values the picture's edges drag. So Main, without the picture, still sets them at every size.

**Main.** The selected band's curve and Monitor side by side, over the table, taking the height the table leaves: the curve
square over its tools, as wide as that height makes it, and Monitor the rest of the width. Where the dock is taller or
wider they grow first. Where that leaves the curve less than 150 pixels square, as in the default dock, the table can't
stand under them, nor beside them at its whole width (about 480): there the curve stands at the left, square, as tall as
Main less its tools' row (about 200 pixels in the default dock), and at its right, in the width it leaves, the table a
band at a time under the band tabs, with the band's key at their row's end, over Monitor, whose Traces and Speed move into its
title's row so that its plot takes the height the band's row leaves (about 90 to 100 pixels). One band shows in all
three, the selected one, which the band tabs set as a band's name does. Why: with the whole table under them, the curve
was 68 to 80 pixels, its axis labels on its line, and Monitor's plot 50 to 62, too small to come first as the owner
asked (above). It is a rule of
what the whole table would leave, not a size, so a taller dock shows the whole table again. Where the dock is narrower
than the table (a third of it, say), Main shows in pages, the curve's and Monitor's first, then the table's.

What edits a band, its strips in the table and its controls in More, is in the band's colour, as its curve and its name's
line are.

- **Compression**: the band's curve, lit up to the level the band's compressor hears, over its tools. It is edited as the
  [Compressor](compressor.md)'s is (the same component): points drag, with Shift to keep them level and Ctrl to keep
  them where they are across; handles bend lines; a right-click adds a point, types a point's levels, picks a line's
  type or deletes; Alt and a click deletes. Its corner reads the point under the pointer as numbers with its line's
  ratio, and the keyboard chooses and moves points (Left and Right, and with Ctrl or Shift the arrows), each run of
  presses one undo step. Its menu has the shapes to start from, copy and paste (also to and from a Compressor), flip,
  smooth and reset, with Freeze and Snap, which have buttons of their own where the toolbar has room.
- **Monitor**: the band's last seconds, scrolling at a speed to set, paused by a click, on the curve's scale (-60 to
  +12 dB). Its Traces menu picks what shows: In, Band In, Out, Heard (the key, in its track's colour and named, while
  the band's Sidechain is on), Gain, All Gains and Input/Output Gains. Each column is drawn across the time it covers,
  so a late refresh draws as wide as it lasted.

The whole table has a row for each of the low, mid and high bands, in the order the sound goes: the band's name (a click selects
the band in place: its curve and Monitor, its row and More's tab follow, so that the pictures shown first stay in view, and
More stays a click away on its button) with
its key at its right end, the keys in one column, which mutes the band with a click and solos it with a right-click (Ctrl+right-click with the bands soloed already), as
a chain's key does, while a right-click on the band's name, here or on its tab at a third of the dock, shows Mute and
Solo, each that parameter's menu (Automate, MIDI Learn, Modulate); its Mode as a
list, and its Input, Attack, Release and Output as value strips, each column named once above the rows. Under them the
Master's row: its Input, Ceiling and Output, and Band Mix, each strip with its name on it. A level dragged in the
bands' picture and its Output strip are the same parameter. The table is as wide as its columns, at the left. A band's
Drive is in More, beside the Ceiling it drives into: with it, the table is wider
than the default dock. Where the dock is narrower than the table (beside the curve in the default dock, or a third of
it), the table shows one band at a time, picked by tabs over it (Low, Mid, High, Master) with the shown band's key at their row's end, its controls each named and wrapping into as many lines as they
need. Where the dock is too low even for those lines, they take more
controls each, and a strip whose name no longer fits shows its value alone (its tooltip names it).

**More.** The band selected, picked by the tabs Low, Mid, High and Master in its title's row (More shows alone in the
default dock, so it has its own picker; a click in the bands' picture selects one too). Beside Main, whose table picks
the band and shows its Mode, More offers neither again: its title names the band ("Low Band"), and its Sidechain stands
where the Mode's buttons were, but for the master, whose Mode the table hasn't. More's band is its
Mode as three buttons (Compress, No Compression, Bypass, unnamed, their words saying what they are; where they don't fit,
as at a third of the dock, a list named Mode) and its Sidechain, over the rest of its controls in the order the sound
goes: Width, Detection (Peak or RMS), for the master Look-Ahead (the low, mid and high bands', one time for all three,
which its help says), Hold, the master's Attack and Release, Slow Release, the Curve and Release Curve as stepped knobs,
Drive, and the low, mid and high bands' Ceiling. What Main's table shows of a band is there alone, one place for each
parameter (the Mode, a list there and buttons here while More shows alone, is the one exception), so that More fits the default dock in two
rows beside the bands' picture, on one page, and beside Main at 1192 by 398. Under the band, the Sidechain part (under
tabs where the dock is too low for both), and at the right end the bands' picture.

- **Sidechain**: the picker of the track the key comes from, the key's Low Cut and High Cut, Listen with the master's
  Hears Mid on its row (the master's compressor's other key, the mid band: in the master's tab it would make the band too
  wide to stand beside the bands' picture in the default dock), and a line saying which bands hear the key, with one
  under it while the master hears the mid band.
- **The bands' picture** draws the three bands across the spectrum, each in its colour and as high as its level (its
  Output), how far its compressor turns it down now hanging from its level (and up from it, in its colour, where it turns
  it up), the spectrum of what the Multiband plays over them, and each crossover's slope (12 or 24 dB) to pick in a top
  corner. Drag a crossover or the low cut's edge left or right; drag a band up or down for its level, from where it was;
  click a band to select it (its row lights in the table, and its curve and Monitor show it); double-click any of them
  to put it back to its default. What a drag would take lights up under the pointer, the pointer shows which way it
  moves, and the hint bar says what it does. It is as wide as its slopes and three bands read (240 pixels, narrowing to
  160 to stand beside the band in the default dock, narrower than the other graphs go), and takes none of the width to
  spare (the owner: "It also doesn't need to expand much").

Where the dock is too low for them all, the parts of a column show under tabs, and where it is too narrow, in pages.
Which band is selected, Monitor's traces and speed, Freeze, Snap and Listen belong to the editor for the session, not to
the project. Each edit of a parameter is one undo step.

## Limits

- Three bands, fixed: bands cannot be added, removed or placed freely.
- The crossovers are minimum phase: no linear-phase crossovers.
- The whole chain is not oversampled; only the saturations run at twice the rate, with no higher setting.
- A new Multiband's limit at 0 dB is a compressor's curve with an attack, not a brick wall: fast peaks pass over it.
  The [Limiter](limiter.md) keeps a ceiling.
- The curve shows nothing under -60 dB, where it puts silence: no level out
  between -60 dB and silence can be drawn. No threshold or ratio is set as a number.
- The bands' picture draws the bands as blocks, not the crossovers' slopes; each band's gain reduction is drawn in its
  block, not along the spectrum.
- Monitor takes the meters once at each refresh of the display: each column is the most they reached since the one
  before, drawn across that time, so a short peak shows, but how it rose and fell within a refresh doesn't.
- A drag of a band's level in the graph starts from the level as modulation plays it, and sets that as the value by
  hand.

## Listening set

Ten minutes, on a whole song, a vocal, a bass with a kick on another track, and pink noise. Hand checks E7 and E19
go further.

| What to play | The setting | Listen for |
| --- | --- | --- |
| A whole song | A new Multiband | Nothing changes (every band's curve is a limiter at 0 dB, which a song under 0 dB never reaches) |
| Pink noise: the test of its split | A new Multiband; drag Low/Mid from 60 Hz to 1 kHz and Mid/High from 2 kHz to 12 kHz while it plays | No hole, bump or whoosh at either crossover as it moves (Linkwitz-Riley bands that add up flat) |
| A whole song | `Multiband/Mastering/Gentle Master` | Denser and more even, the lows not pumping the highs, no dulling |
| A vocal | `Multiband/Mixing/De-esser Split Band` | The "s" sounds come down, the voice's body untouched |
| A bass, with a kick on another track as the sidechain | A new Multiband; choose the kick's track as its sidechain (it sets the low band to duck) | Only the bass's lows duck under each kick; its mids and top stay |
| A drum loop | `Multiband/Creative/Upward Squash` | The quiet tails and room come up between the hits |
| A bass | Low band Drive +60 %, Ceiling -6 dB; take Drive back to 0 % while it plays | Rounder and thicker lows; the saturation goes and comes without a click |
| A drum loop, Master Input +12 dB | The default curves (a limit at 0 dB with an attack) | The Limits' weakest place: the hits' fast peaks pass over 0 dB, where a Limiter keeps a ceiling; whether you hear them crack |

## Verdict

- Its bands add up flat (Linkwitz-Riley crossovers, the sound mixed back through the same all-pass), its look-ahead
  puts a band down as a peak arrives, its saturation plays at twice the rate by its antiderivative, and its latency is
  fixed at 10 ms and 12 samples whatever the settings (this page). No measure of its gain's moves against the
  Compressor's is written down.
- Against a flagship multiband dynamics plug-in: three fixed bands, none added, removed or placed freely; minimum-phase
  crossovers (a linear-phase Multiband is after 1.0: [roadmap](../../roadmap.md#after-10)); the chain not oversampled
  past its saturations (no backlog row for bands or oversampling).
- Its curve shows nothing under -60 dB, and each band's gain reduction is drawn in its block, not along the spectrum
  (no backlog row).
- **Near it: bands of free number and place, and linear-phase crossovers** (by measurement; to be confirmed by ear).

## In the code

- DSP: `src/devices/dynamics/Multiband.h`, `src/devices/dynamics/Multiband.cpp`; the curve in
  `src/devices/dynamics/DynamicsCurve.h`; the saturation's oversampling and anti-aliasing in
  `src/devices/dsp/Oversampling.h` and `src/devices/dsp/Saturation.h`.
- What choosing a sidechain sets: `src/song/mixer/Sidechain.cpp`.
- Editor: `src/ui/devices/MultibandEditor.h`, `src/ui/devices/MultibandEditor.cpp`; the curve in
  `src/ui/devices/DynamicsCurve.h`; the sidechain's picker in `src/ui/devices/SidechainMenus.h`.
- Tests: `tests/MultibandTests.cpp`, `tests/MultibandEditorTests.cpp`, `tests/AntialiasingTests.cpp` (the
  saturation), `tests/SidechainTests.cpp`.
- Presets: `resources/presets/Multiband/` (see [presets.md](../../presets.md)).
