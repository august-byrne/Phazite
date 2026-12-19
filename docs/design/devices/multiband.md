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
| Low Frequency | 20 Hz to 2 kHz | 120 Hz | The crossover between the low and mid bands. Labelled Low Freq. |
| High Frequency | 500 Hz to 20 kHz | 5 kHz | The crossover between the mid and high bands; never below the low one. Labelled High Freq. |
| Low Slope, High Slope | 12 dB, 24 dB | 24 dB | Each crossover's steepness, per octave. |
| Look-Ahead | 0 to 5 ms | 2 ms | How far the low, mid and high bands' compressors look ahead. |
| Band Mix | 0 to 100 % | 100 % | How much of what goes to the master band is the three bands, against the sound as it came in. |
| Low, Mid, High Solo | Off, On | Off | Only the soloed bands play, and the master band after them. The master has no solo. |
| Master Hears Mid | Off, On | Off | The master's compressor hears the mid band in place of what it plays, to duck, gate or de-ess the whole sound by its mids; the low and high bands' compressors are off meanwhile. While the master's Sidechain is on, it hears the key instead. Labelled Hears Mid. |

### Each band (Low, Mid, High and Master)

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Mode | On, Comp Off, Muted, Off | On | Comp Off leaves out the compressor alone. Muted silences the band. Off passes the band as it came: a low or high band that is off goes into the mid band, which then covers its room. |
| Width | -100 to +100 % | 0 % | The band's stereo width: mono at -100 %, as it is at 0 %, twice as wide at +100 %. |
| Input | -24 to +24 dB | 0 dB | A gain into the band's compressor. |
| Output | -24 to +24 dB | 0 dB | A gain after it: the band's level. The master's is the level of what comes out. The low, mid and high bands' are the Low, Mid and High knobs under the bands' graph. |
| Attack | 0 to 500 ms | 10 ms; the master 2 ms | How fast the compressor grips. The master also looks ahead by its attack, up to 5 ms. |
| Release | 0 to 2000 ms | 0 ms | The first release, which speeds up and is done in its time. |
| Slow Release | 0 to 2000 ms | 100 ms | The second release, which slows into the gain. The two together make an S. |
| Hold | 0 to 1000 ms | 20 ms | How long the detector holds a peak, or the time it averages over. |
| Curve | 1 to 8 | 2 | How many smoothing stages the attack and the second release go through: 1 starts sharply, 8 roundly. |
| Release Curve | 1 to 8 | 3 | How far the first release speeds up. |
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

Choosing a sidechain for a Multiband whose parameters are all still as it was made sets it up to duck its lows, in
the same undo step: the low band's Sidechain on, its curve 8:1 over -30 dB, its Attack 1 ms and its Slow Release 150 ms,
and the key's High Cut at 150 Hz when the key's track plays a Drum Sampler.

**Listen** plays the key, as the bands hear it through the cuts, in place of what comes out, as late as it and faded
over 5 ms, while its switch is on and the editor shows. It stops half a second after the editor last asked. It is not
a parameter and is not saved.

## Its editor

Two parts side by side, on one page in the default dock.

**Bands.** The three bands across the spectrum, each in its colour and as high as its level (its Output), with the
spectrum of what the Multiband plays over them and each crossover's slope (12 or 24 dB) to pick in a top corner. Drag a
crossover or the low cut's edge left or right; drag a band up or down for its level, from where it was; click a band
to show it in the Band part; double-click any of them to put it back to its default. What a drag would take lights up
under the pointer, the pointer shows which way it moves, and the hint bar says what it does. Under the graph, always
with it, are the knobs Low Cut, Low Freq, High Freq and Look-Ahead, and Low, Mid, High and Band Mix. A level dragged in
the graph and its knob are the same parameter.

**Band.** Tabs for Low, Mid, High and Master show one band at a time: its curve, lit up to the level its compressor
hears, with its menu; its mode; its switches (Solo and Sidechain; for the master, Sidechain and Hears Mid); and its
knobs Input, Width, Drive and Ceiling, Attack, Release, Hold and Slow Release, the Curve and Release Curve boxes, Peak
or RMS, and for the master its Output. The curve is edited as the [Compressor](compressor.md)'s is (the same component):
points drag, with Shift to keep them level and Ctrl to keep them where they are across; handles bend lines; a
right-click adds a point, types a point's levels, picks a line's type or deletes; Alt and a click deletes. Its corner
reads the point under the pointer as numbers with its line's ratio, and the keyboard chooses and moves points (Left and
Right, and with Ctrl or Shift the arrows), each run of presses one undo step. Its menu has the shapes to start from,
copy and paste (also to and from a Compressor), flip, smooth and reset, with Freeze and Snap.

Two things share the Band part's space where the dock is narrow, and show beside it where there is room:

- **Monitor**, by its switch, in place of the band's knobs: the selected band's last seconds, scrolling at a speed to
  set, paused by a click, on the curve's scale (-60 to +12 dB). Its Traces menu picks what shows: In, Band In, Out,
  Heard (the key, in its track's colour and named, while the band's Sidechain is on), Gain, All Gains and Input/Output
  Gains. Each column is drawn across the time it covers, so a late refresh draws as wide as it lasted.
- **Sidechain**, by a tab after the bands', in place of the band: the picker of the track the key comes from, the
  key's Low Cut and High Cut, Listen, and a line saying which bands hear the key.

Which band shows, Monitor's switch, traces and speed, the Sidechain tab, Freeze, Snap and Listen belong to the editor
for the session, not to the project. Each edit of a parameter is one undo step.

## Limits

- Three bands, fixed: bands cannot be added, removed or placed freely.
- The crossovers are minimum phase: no linear-phase crossovers.
- The whole chain is not oversampled; only the saturations run at twice the rate, with no higher setting.
- A new Multiband's limit at 0 dB is a compressor's curve with an attack, not a brick wall: fast peaks pass over it.
  The [Limiter](limiter.md) keeps a ceiling.
- The curve is small in the dock, and shows nothing under -60 dB, where it puts silence: no level out
  between -60 dB and silence can be drawn. No threshold or ratio is set as a number.
- The bands' graph draws the bands as blocks, not the crossovers' slopes, and shows no gain reduction on the spectrum.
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
| Pink noise: the test of its split | A new Multiband; drag Low Freq from 60 Hz to 1 kHz and High Freq from 2 kHz to 12 kHz while it plays | No hole, bump or whoosh at either crossover as it moves (Linkwitz-Riley bands that add up flat) |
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
- Its curve is small in the dock and shows nothing under -60 dB; no gain reduction drawn on the spectrum (no backlog
  row).
- **Near it: bands of free number and place, and linear-phase crossovers** (by measurement; to be confirmed by ear).

## In the code

- DSP: `src/devices/dynamics/Multiband.h`, `src/devices/dynamics/Multiband.cpp`; the curve in
  `src/devices/dynamics/DynamicsCurve.h`; the saturation's oversampling and anti-aliasing in
  `src/devices/dsp/Oversampling.h` and `src/devices/dsp/Saturation.h`.
- What choosing a sidechain sets: `src/model/mixer/Sidechain.cpp`.
- Editor: `src/ui/devices/MultibandEditor.h`, `src/ui/devices/MultibandEditor.cpp`; the curve in
  `src/ui/devices/DynamicsCurve.h`; the sidechain's picker in `src/ui/devices/SidechainMenus.h`.
- Tests: `tests/MultibandTests.cpp`, `tests/MultibandEditorTests.cpp`, `tests/AntialiasingTests.cpp` (the
  saturation), `tests/SidechainTests.cpp`.
- Presets: `resources/presets/Multiband/` (see [presets.md](../../presets.md)).
