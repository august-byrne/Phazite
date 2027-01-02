# Vocoder

*Design section 9.*

Put on a voice's track, it makes another sound, the carrier, speak with the voice: the robot voice and the talking
synth. The voice is what passes through the device; the carrier is a buzz or a noise of its own, the voice itself, or
another track picked as its sidechain.

## Parameters

The editor's header holds the Carrier; its Main the Pitch, the Voice and the Output beside the bands; its More the
Range and the Response.

### Carrier

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Carrier | Buzz, Noise, Voice, Track | Buzz | What speaks. Buzz is a bright saw; Noise a whisper; Voice the voice itself, which the Formant makes larger or smaller; Track the sound of the track picked as the device's sidechain. A change fades the sound out and in again over 10 ms each way. |
| Pitch | -24 to +24 semitones | 0 | The buzz's pitch, from C3. Automating it plays a tune. |

### Voice

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Formant | -12 to +12 semitones | 0 | Moves the bands the carrier plays through up or down against the bands that listen, for a smaller or larger voice. |
| Unvoiced | 0 to 100 % | 50 % | Adds noise to the carrier where the voice has consonants ("s", "t"), so that they stay clear. |

### Range

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Bands | 8, 12, 16, 24, 32, 40 | 16 | How many bands the voice and the carrier are split into. A change fades the sound out and in again over 10 ms each way. |
| Low Frequency | 40 Hz to 1 kHz | 100 Hz | The lowest band's centre. The editor calls it Low. |
| High Frequency | 2 to 18 kHz | 10 kHz | The highest band's centre, kept at least one and a half times the lowest. The editor calls it High. |
| Band Width | 25 to 200 % | 100 % | How wide each band is: at 100 % neighbouring bands meet at their -3 dB points. |

### Response

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Attack | 0.5 to 50 ms | 2 ms | How fast a band's level follows the voice up. |
| Release | 5 to 500 ms | 20 ms | How fast a band's level follows the voice down. |
| Brightness | -100 to +100 % | 0 % | Tilts the bands' levels around 1 kHz, by up to 3 dB an octave either way. |
| Width | 0 to 100 % | 0 % | Sends the bands left and right in turn. The mono sum stays as it was. |
| Output | -24 to +24 dB | 0 dB | A gain on what goes out. |
| Mix | 0 to 100 % | 100 % | How much of what plays is the vocoder's sound and how much the voice as it came in. The device's runner applies it, not the vocoder; it is in the device's line in the Devices view ([Devices](../devices.md)). |

## How it works

It is a channel vocoder. The voice, both sides together, goes through a bank of band-pass filters, spaced evenly on a
logarithmic scale from the Low Frequency to the High Frequency, each band two second-order sections. Each band's level
is followed with the Attack and the Release, but never faster than two cycles of the band's centre, so that the follower
tracks the level and not the wave. The carrier goes through a second bank with the same widths, its centres moved by the
Formant, and each of its bands is multiplied by the voice's level in the matching band. With any carrier but the voice
itself, a band of the voice quieter than -70 dB plays nothing.

The carriers: Buzz is a band-limited saw at C3 moved by the Pitch, so the vocoder speaks the moment it is put on a
voice; Noise is white noise from a fixed seed, so a render is the same each time; Voice is the voice itself; Track is
the sound of the sidechain's track, both sides together, and silence while none is picked.

The carrier is evened out band by band: each band is divided by the loudest of the carrier's levels there and in its two
neighbours, so that a lone harmonic isn't raised in the bands around it. That level is an average over 20 ms, never
taken as less than a floor: 12 dB under what the band would hold of pink noise as loud as the carrier has been lately.
So a band the carrier hardly reaches, and the carrier's tail, stay down, the vocoder is about as loud as the voice
whatever the carrier, and it is silent when the carrier is. Where the carrier comes in, as it starts or after a rest of
60 to 80 ms, its averages begin anew, of what it plays from there: with the rest in them, a synth's chord came in by up
to 24 dB louder than it went on. It comes in where it is 12 dB over the loudest it has been until 5 ms before, which is
remembered for longer than a low note's cycle, so that the peaks of a thin pulse wave don't count.

A voice that carries itself is evened out by its own shape, so that the Formant moves that shape and leaves its pitch and
its level. Each band's gain is the voice's shape where the band listens over its shape where it plays, worked out every
16 samples and glided to:

- **Followed alike.** Both shapes rise with the Attack and fall with the Release: a voice is a train of pulses, whose
  peaks a quick follower reads and whose average a slow one does, and two that fell at different times would raise the
  room after every word.
- **Across the harmonics.** A shape is the loudest level of the bands within half the space between two of the voice's
  harmonics, fading to nothing at the whole of it, so that the space between two isn't taken for a quiet place in the
  voice. The space is the voice's pitch, followed over 20 ms: its lowest band within 26 dB of the loudest under 1.5 kHz,
  read from levels that fall at once, whatever the Release.
- **As loud as it is sung.** What the bands play together is held to the power of what they hear, by up to 12 dB either
  way. A high note has a harmonic or two near its formants, and where they fall on them would else decide how loud it
  comes out.

No band is raised from lower than 40 dB under what it would hold of pink noise as loud as the voice is now, and none is
shut. A voice's highs lie above that, so a soft phrase keeps them right after a loud one, and the room after a word
plays within about 4 dB of how it came in, however quiet it is. With the Formant at 0 the voice plays as it came in,
within 2 dB in each octave at any Attack and Release. Moved by 5 semitones, an "a" sung at 110 or 220 Hz lies 2.6 to 4.4
dB RMS from the shape asked for, where the voice left alone lies 9 to 10 from it, and sung anywhere from 110 to 880 Hz
it comes out within 2.4 dB of how loud it went in (`tests/VocoderTests.cpp`). Forty bands from 100 Hz to 10 kHz at a
Band Width of 70 % come the nearest.

Unvoiced measures what share of the voice is above 4 kHz and adds white noise to the carrier for it: none at a share of
30 %, all of it at 60 %, as loud as the carrier has been lately times the Unvoiced, so a silent carrier stays silent. To
a voice that carries itself it adds as much as the voice is loud now, or its last word would hiss on after it.

Every other band plays upside down, so that neighbouring bands add up where they overlap instead of cancelling.
Width pans the even bands one way and the odd bands the other. The vocoder has no latency.

For how a sidechain's track is picked and what it hears of a muted or soloed track, see [Devices](../devices.md).
Picking a track for the vocoder makes Track the carrier in the same undo step.

## Its editor

A hardware vocoder's bank of lights over its bands. At rest the picture draws each band faintly, a bell where the
carrier plays that band, as wide as Band Width makes it (its two band-pass sections, `Vocoder::getBandShape()`), so that
Bands, Low, High, Band Width and Formant show before anything plays, and calmly, with no grid of unlit lights. While a
voice sounds, a column of lights stands over each band, as high as the voice is in it, over a mark where the band
listens to the voice, so the Formant shows as the columns leaning away from their marks. The columns and the marks stand
over the frequencies' numbers along the bottom, which read while the lights are lit; the lights' scale, -60 dB at a
column's foot to 0 dB at its top, is numbered every 12 dB up the left, and the bands at rest are drawn on it, from 0 dB
down to -30 dB, half-way. It shows how loud the carrier plays and has a light for the consonants it hears. Of the
carrier, which the header names, it says only what the header doesn't: the buzz's note ("Buzz C3"), or, in the warning
colour, "Track: pick one in the header" while Track has no track.

A drag sideways over the picture moves the Formant, as one undo step: the pointer is a left-and-right arrow there, the
lines from the marks to the columns light up, and the hint bar says what a drag does. The picture says how many bands
there are and their range ("40 bands  80 Hz to 12 kHz") wherever that fits beside what it says of the carrier, with
More's controls beside it or not: the picture is where the bands are seen, and it says what they are.

The Carrier is the header's, its four buttons (a list where the header is narrow), each with a tooltip of what it
plays, and with them the picker of the carrier's track (after them, or under them where the header is narrow), faint while the carrier isn't Track: its tooltip and its menu
still work, and picking a track makes Track the carrier in the same undo step. Main is the picture first, taking the
width, then the Pitch, faint and still but for the Buzz, which it tunes, Formant and Unvoiced as large knobs, and the
Output under them at the right end, all one part: at a third of the dock, a page of its own named Controls, after the
bands' page named Bands, the Pitch and the Output in a row over Formant and Unvoiced. More is the Range (Bands, a stepped knob, Low,
High, Band Width) and the Response (Attack, Release, Brightness, Width). In the default dock Main shows whole, with no
pages or tabs; from 1192 pixels wide, Main and More show side by side.

## Limits

- The Buzz is one saw at one pitch. It takes no notes, so it can't play chords, and it doesn't follow the voice's
  pitch; a tune needs Pitch automated, or a synth's track as the carrier.
- No level, pan or solo for single bands, and no freeze of the voice's shape.
- 40 bands at most, and the voice and a Track carrier are each taken as mono.
- The device goes on the voice's track, with the carrier as its sidechain. It can't go on the carrier's track with the
  voice as its sidechain, as some vocoders work.
- No switch for the evening-out of the carrier: it is always on.
- A voice that carries itself is read at one pitch, its lowest. A lower sound within 26 dB of it, a hum or a second
  voice, is taken for it, and a note moved by the Formant then plays 5 to 10 dB quieter. A leap of two octaves up does
  the same for 0.14 s; one of an octave doesn't.
- With 8 bands the Formant hardly moves a voice's formants: they lie further apart than it moves them.

## Listening set

Ten minutes, on a spoken or sung vocal of your own, with a synth playing chords on another track.

| What to play | The setting | Listen for |
| --- | --- | --- |
| A spoken phrase | A new Vocoder (Buzz at C3, 16 bands) | The words are understood, as a robot speaks them, at about the voice's level |
| The same phrase | `Vocoder/Voices/Robot Voice`, then `Vocoder/Voices/Whisper Voice` | A clear robot; a whisper whose words are still clear |
| A sung phrase, with a synth's chords on another track | `Vocoder/Sidechain/Synth Choir`, the synth's track as its carrier | The chords sing the words, in tune with the synth; silent when the synth is |
| A phrase with many "s" and "t" sounds | Unvoiced at 0 %, then 100 % | At 0 % the consonants smear; at 100 % they stay clear |
| The same phrase | `Vocoder/Formant/Formant Down`, then `Vocoder/Formant/Formant Up` | A larger, then a smaller voice, the words still clear |
| The phrase: the test of its bands | Bands 8, then 40, while it plays | 8 coarse and buzzy, 40 near speech; the change fades without a click |
| A sung melody | Buzz, Pitch 0 | The Limits' weakest place: the buzz stays on one note whatever the voice sings, and takes no chords; whether that is how you would use it |

## Verdict

- Its band followers never move faster than two cycles of their band, the carrier is evened band by band so the
  vocoder sounds about as loud as the voice whatever the carrier, and it is silent when the carrier is (this page). No
  measure of its intelligibility is written down.
- Against a flagship vocoder: its own carrier is one saw at one pitch that takes no notes, so chords need another
  track; no level, pan or solo for single bands; no freeze of the voice's shape; the voice taken as mono; no pitch
  tracking of the voice (no backlog row).
- **Short of it: a carrier that plays notes and chords, and controls for single bands** (by measurement; to be
  confirmed by ear).

## In the code

- DSP: `src/devices/vocoder/Vocoder.h`, `src/devices/vocoder/Vocoder.cpp`; its filters, `src/devices/dsp/Filters.h`;
  the level followers, `src/devices/dsp/Envelopes.h`; the buzz, `src/devices/dsp/Oscillators.h`.
- Editor: `src/ui/devices/VocoderEditor.h`, `src/ui/devices/VocoderEditor.cpp`; the carrier's picker,
  `src/ui/devices/SidechainMenus.h`.
- Tests: `tests/VocoderTests.cpp`, `tests/SidechainTests.cpp`, `tests/EffectEditorTests.cpp` (the editor),
  `tests/RealtimeAuditTests.cpp`.
- Presets: `resources/presets/Vocoder/` ([presets.md](../../presets.md)).
