# Pitch

*Design section 9.*

Moves a sound's pitch as it plays, by up to two octaves, and its formants on their own, by up to one: a voice an octave
down that is still that singer, the same notes from a larger or a smaller one, an octave under a bass, a double beside a
vocal. A clip's own pitch does that for a recording alone; Pitch follows automation and what plays live, on any track.

Whether Phazite gets it is still the owner's to say ([open question 57](../../open-questions.md)).

## Parameters

The editor's header holds the Mode.

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Mode | Voice, Bass, Chords | Voice | Voice follows one voice at a time: a singer, a speaker, a lead. Bass does the same for a bass or an 808, whose notes are too low for Voice, and later. Chords moves any sound, chords, drums and whole mixes among them. |
| Pitch | -24 to +24 semitones, by whole ones | 0 | How far the sound is moved. |
| Fine | -50 to +50 cents | 0 | Added to the Pitch. |
| Formant | -12 to +12 semitones | 0 | Moves the formants, the resonances that say how large what sings or plays is: larger below 0, smaller above. |
| Keep Formants | on, off | on | On, the formants stay where they are however the Pitch goes, and Formant moves them from there. Off, they go with the pitch, as on a tape played faster or slower, and Formant is added. |
| Glide | 0 to 2000 ms | 0 ms | How long the sound takes to reach a new Pitch, evenly. |
| Spread | 0 to 50 cents | 0 cents | Moves the left side up and the right side down by as much. |
| Delay | 0 to 100 ms | 0 ms | Plays what is moved later than the sound that came in. |
| Mix | 0 to 100 % | 100 % | How much of what plays is the moved sound and how much the sound as it came in, which the device's runner delays by the latency, so that the two are in time ([Devices](../devices.md)). |

With Spread, Delay and a Mix of about half, one voice sounds as two: a double.

## How it works

Two shifters: one for Voice and Bass, one for Chords. The device makes the one its Mode needs as it is prepared.

**Voice** (`VoiceShifter`) works on the sound itself. It follows the voice's pitch, from 60 to 1,500 Hz, a frame every 2
ms (`VoiceTrack`): each frame compares the last stretch of the sound with the one a lag before it, and the pitch is the
way through the frames that costs least, so that one odd frame doesn't throw it an octave off and back. What lies under
45 Hz, a room's rumble, is left out of what it compares. Each period of the voice gets a mark, where the sound is most
like it was a period before, and what comes out is made of grains about two periods long, cut around those marks and
laid as far apart as the new pitch's periods are. A grain holds the voice's formants as they are; read faster or slower,
it moves them. Where the sound has no pitch (a consonant, a breath) a mark lies every 5 ms and each grain is played
once, where it was, so that noise stays noise and a consonant stays in its place.

**Bass** is the same shifter for a voice 2.5 times lower, from 24 to 600 Hz: it follows it as if it were a singer's,
from a tape played 2.5 times slower. It is a mode of its own because it has to hear 2.5 times as much of a sound before
it can say its pitch: Voice would come out as late, were it to go as low.

**Chords** (`ChordShifter`) works on the spectrum, a window of 4,096 samples (85 ms at 48 kHz), eight to a window. Each
peak of the spectrum moves whole, with the bins around it, to where its partial goes, turned so that it goes on from the
frame before (the phase-locked vocoder of Laroche and Dolson). Such a window spreads a beginning over its length, so the
shifter hears hits as they come (`HitFinder`: the lows, the middle and the highs apart): a hit cuts the window in the
bands it stands out in, and the partials that begin with it start in step at that moment. What comes out of silence
without a hit starts in step too, not from what rounding left in that silence, so that every compiler's build plays it
alike. Moving the pitch takes the formants along; the outline of the spectrum (`SpectrumOutline`: its "true envelope",
with the gaps between far partials filled first) puts them back, or elsewhere. It raises a partial by at most 35 dB, so
that what was silence isn't dug up.

Both shifters move the two sides by the same periods and the same peaks, so that a sound stays where it is between them.
What plays came in a while ago and is moved as it was set then: a change of the Pitch lies on the sound it was made for.
With nothing moved, both give back the sound itself, to the last digits of a float. Nothing in either is random, and
both play the same whatever size of block the sound comes in.

**Latency:** 34 ms in Voice and 85 ms in Bass, two periods of the lowest voice each follows; in Chords 3,072 samples at
44.1 and 48 kHz, 70 and 64 ms (at higher rates as many times more). The other tracks are delayed to match. While Low
Latency is on, the device is left out of what plays ([Devices](../devices.md)). As the latency is the mode's, a change
of the Mode prepares the device anew, as the EQ's Phase does, and automation doesn't move it.

**Why not Rubber Band,** which Phazite uses for clips and which [open question 57](../../open-questions.md) names: its
live shifter allocates memory as it is reset, which the audio thread may not do; its delay changes with the pitch; and
it costs about 7 % of a core, where Voice and Bass cost about 1 % and Chords under 3 %. On the sounds it was tried with
(sung vowels, chords, basses, drums and mixes, moved from an octave down to an octave up), these two shifters also
stayed nearer to the sound: to where the partials belong, to the vowels' formants, and to the hits' edges.

## Its editor

The picture is a piano roll of the last four seconds, C0 to C8, each C a line with its name, middle C's brighter: the
notes that came in, faint, and over them, in the device's colour, the notes that go out, as far from them as the sound
is moved. In Voice and Bass there is one, the voice's; its corner names it, and the note it becomes ("A3 to E4"). In
Chords there are up to twelve, the partials the shifter moves, the louder ones brighter, and no name, as they are no
notes of a tune. It rests in silence and while the device is off.

A drag up or down anywhere on the picture moves the Pitch by as many semitones as the notes move, as one undo step: the
pointer is an up-and-down arrow there and the hint bar says what a drag does.

Beside the picture, the Pitch, large, with Fine and Glide; under it the Formant, large, with Keep Formants; then Double:
Spread over Delay. In the default dock everything shows, with no tabs. At a third of the dock it has four pages: Notes,
Tuning, Timbre and Double.

## Limits

- Voice and Bass follow one voice: two notes at once (a chord, a voice doubled already, a room's long echo) sound rough
  in them. That is what Chords is for.
- Voice leaves a note under about 60 Hz where it is, as it hears no pitch in it; Bass does so under about 24 Hz.
- In Bass a note cut short sounds on for 20 to 50 ms, a period or two of it.
- In Chords, partials less than about 45 Hz apart are moved as one, so close notes in the bass beat; a hit is a little
  softer than it was; and a voice an octave down keeps its vowels only to 4 to 8 dB.
- An octave up in Voice, a high voice is quieter, by up to 5 dB.
- Too late to sing or play through: the least delay is 34 ms.
- No tuning to a scale, no harmonies (put two on two tracks, or in a container's chains) and no feedback.
- Glide draws the Pitch, not Fine or the Formant.

## Listening set

Ten minutes, on a spoken and a sung vocal, a bass, a chord part and a drum loop of your own.

| What to play | The setting | Listen for |
| --- | --- | --- |
| A sung phrase | A new Pitch, Pitch +5, then -5 | The same singer on other notes; the words, the breaths and the "s" sounds as they were |
| The same phrase | `Pitch/Voices/Larger Singer`, then `Pitch/Voices/Smaller Singer` | The same notes from a larger, then a smaller singer |
| A spoken phrase | `Pitch/Voices/Giant Voice`, then `Pitch/Voices/Small Voice` | The words stay clear; no crackle between them |
| The sung phrase in the mix | `Pitch/Doubles/Tight Double`, then `Pitch/Doubles/Wide Double` | Two takes rather than one take with an echo; still there in mono |
| A bass line | `Pitch/Basses/Octave Above`, then `Pitch/Basses/Sub Octave` | An octave over it that a phone can play, then one under it, both in time and with no warble |
| A chord part | `Pitch/Chords/Octave Up`, then `Pitch/Chords/Octave Down` | Each note clear, no swimming; the stabs start when they did |
| A drum loop | Chords, Pitch +3, then -3 | The hits' edges: softer than they were by how much, and nothing heard before them. The Limits' weakest place |
| A whole mix | `Pitch/Chords/Pitched Down` | The song a minor third lower, its drums and its width as they were |

## Verdict

- Voice puts a sung vowel within a cent of where it says, keeps its formants to 1.3 dB up to 220 Hz and to 3.1 dB at
  440 Hz, and moves them to within 1.5 dB. Chords puts a chord's notes within a cent and keeps their loudness within
  0.6 dB; of what comes with a hit, what sounds before it is 35 dB down (`tests/PitchTests.cpp`).
- Against a flagship: one voice out, with no harmonies; no tuning to a scale; no formants drawn; a latency too long to
  sing through.
- **Near it, as a shifter; harmonies and tuning are other devices' work** (by measurement; to be confirmed by ear).

## In the code

- DSP: `src/devices/pitch/Pitch.h`, the device; `VoiceShifter.h` and `VoiceTrack.h`, Voice's and Bass's shifter and the
  voice's pitch; `ChordShifter.h`, `HitFinder.h` and `SpectrumOutline.h`, Chords' shifter, its hits and its formants;
  `Shifter.h`, what the two have in common.
- Editor: `src/ui/devices/PitchEditor.h`, `src/ui/devices/PitchEditor.cpp`.
- Tests: `tests/PitchTests.cpp`, `tests/PitchEditorTests.cpp`, `tests/DeviceConformanceTests.cpp`,
  `tests/GoldenMixerTests.cpp`, `tests/RealtimeAuditTests.cpp`.
- Presets: `resources/presets/Pitch/` ([presets.md](../../presets.md)).
