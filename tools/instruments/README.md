# instruments

Makes Phazite's own instruments (`resources/instruments/*.phaziteinstrument`) and drums (`resources/drums/*.json`) from
recordings of real ones. A file holds measurements, no recording. What is measured and why is on [the sampler's
page](../../docs/design/devices/sampler.md), "Instruments made of measurements", and [the drum
sampler's](../../docs/design/devices/drum-sampler.md), "Drums made of measurements"; how a file is written, in
`src/model/devices/MeasuredInstrumentFile.h` and `src/devices/drums/MeasuredHits.h`.

| File | What it holds |
|---|---|
| `measure.py` | Downloads an instrument's recordings, measures its notes and writes its file. |
| `recipes.json` | How each instrument is made: its recordings, which notes of them, and how its notes end. |
| `hits.py` | The same for drums and percussion, hit by hit. |
| `drums.json` | How each drum is made: its recordings, its microphones' levels, and what an engineer does to them. |

## Making them

It needs Python 3.12 or newer with numpy, scipy and soundfile, in an environment of its own:

```
python -m venv <a folder outside the repository>
<that folder>\Scripts\python -m pip install numpy scipy soundfile
<that folder>\Scripts\python tools\instruments\measure.py <a folder for the recordings> "Nylon Guitar"
```

Without a name it makes them all, which downloads some 6 GB. The same recordings make the same file. `hits.py` is run the
same way, by a kit's name (`Acoustic`, `Percussion`); it downloads 1.2 GB.

## A recipe

| Name | What it says |
|---|---|
| `name` | The instrument's, which its file is called by. |
| `source` | Where its recordings are from and what allows their use, as a sentence: the file carries it. |
| `kind` | `plucked` for a string, whose partials are multiples of its pitch; `struck` for a bar, whose strongest lines are looked for. |
| `recordings` | The sources, each a `page` that links to recordings or an `archive` (a tar file) of them, and a `pattern` that takes the names wanted. Its groups say what a name tells: `note`, `last` (a recording of a scale, up to this note), `dynamic` and `string`. `as` renames a dynamic. |
| `strings` | A plucked instrument's open strings: of the strings a note was recorded on, the one with the lowest fret is taken. |
| `low`, `high`, `every`, `near` | A note is measured every so many keys from the lowest to the highest: of the notes within `near` keys of each place (1), the one nearest the middle of the notes around it, so that no odd pluck speaks for its keys. |
| `ring` | Where that middle is, from 0 to 1 (0.5): over it, notes that ring longer and brighter are taken. A double bass's open strings are such, and a bass has to be heard. |
| `seconds` | How long the notes are measured; past it they fall on as they did. |
| `partials`, `top`, `floor` | The most partials kept (32), up to which frequency (14.5 kHz); a bar's lines this far under its strongest are left to the noise (-62 dB). |
| `release`, `spread` | How long a note rings on once its key comes up, in seconds, and how far apart the lowest and the highest sit, from 0 to 1. |
| `layers` | The dynamics, from soft to hard, each with the velocities it plays at. |

Recordings must be free for any use: in the public domain, under CC0, or offered without restrictions by whoever made
them. Add the source to [docs/third-party.md](../../docs/third-party.md).

## A drum's recipe

| Name | What it says |
|---|---|
| `archive` | A zip file its recordings are in. |
| `microphones` | The recordings of one hit, one for each microphone, by their names in the zip (`{hit}` stands for the hit's), and how loud each is in the mix, in decibels. |
| `hits` | The hits measured, from soft to hard. |
| `equalizer` | What is done to the mix: `cut lows` below a frequency, a `bell` (frequency, decibels, width), or `lift highs` above one. |
| `modes` | The most ringing modes kept: 12 for a snare, 16 for other skins, bells and wood, none for a cymbal or a shaker. |
| `seconds` | How long it rings at most. |

## Checking one

`tests/MeasuredInstrumentTests.cpp` checks every instrument: that it is read, plays every key at every velocity, keeps its
notes even, strikes none twice and takes at most 64 MB; and `tests/MeasuredHitTests.cpp` every drum. The preset report
([docs/presets.md](../../docs/presets.md), "Checking them") writes its presets, and a kit's pads, as WAV files to listen
to.
