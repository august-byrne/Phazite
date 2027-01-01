# Amp

A guitar's or a bass's way from its cable to the microphone. It plays through a capture of a real amp or pedal, a neural
network that [Neural Amp Modeler](https://www.neuralampmodeler.com) trained to sound as that one amp does at one setting,
and through a cabinet, the impulse response of a speaker. Players share thousands of both; Phazite comes with none, and
the user loads their own. It colours a sound by a recording of real gear, where the [Saturator](saturator.md) does it by
a curve.

The library that plays the captures is Neural Amp Modeler's own, NeuralAmpModelerCore, which works with Eigen's matrices
([third-party.md](../../third-party.md)); Eigen's licence, MPL-2.0, is among those Phazite takes code under since
2026-12-24 ([decisions.md](../decisions.md)).

## Parameters

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| Gain | -24 to +24 dB | 0 dB | How hard the capture is driven, as an amp's input takes a louder guitar. |
| Gate | Off, On | Off | Silence between the notes, whose hum and hiss the capture's drive would make as loud as they are. |
| Gate Threshold | -90 to 0 dB | -60 dB | The level that opens the gate, after the Gain. Labelled Threshold. |
| Gate Release | 10 to 1,000 ms | 100 ms | How long the closing gate takes to fall by 60 dB. Labelled Release. |
| Bass | -12 to +12 dB | 0 dB | A shelf at 150 Hz, after the capture. |
| Middle | -12 to +12 dB | 0 dB | A bell at 500 Hz. |
| Treble | -12 to +12 dB | 0 dB | A shelf at 2 kHz. |
| Cabinet | Off, On | On | Whether the sound goes through the cabinet's response. With none loaded it does nothing. |
| Output | -36 to +24 dB | 0 dB | The level after all of it. |

## How it works

In order: Gain, Gate, the capture, Bass, Middle and Treble, the Cabinet, Output. With no capture loaded, the sound passes
through everything else, in stereo.

- **The gate** comes before the capture, where the guitar is still far louder than its hum: after it, the drive has
  brought the two close together. It opens in half a millisecond, so that a pick's attack stays. It closes once the sound
  has been 6 dB under the Threshold for 30 ms, longer than half a wave of a bass's lowest string, so that neither a low
  note nor one dying away makes it chatter.
- **The capture** is one amp heard by one microphone, so both sides go in as one, their mean, and come out alike. A
  network gives a small constant even for silence, which a high-pass at 5 Hz takes out (`dsp/DcBlocker.h`), so that the
  Amp is silent in silence, and rests.
- **Bass, Middle and Treble** are plain filters, flat at 0 dB, where they pass the sound bit for bit. A capture already
  holds its amp's own tone controls where they were set. A copy of an amp's tone circuit is never flat, and would colour
  it a second time.
- **The cabinet** plays its first 1.5 s through the Reverb's convolution (`ImpulseSpace`), at no latency, its level made
  even so that a loud response and a quiet one compare fairly. Many captures are of a whole rig, cabinet included: the
  switch turns this one off without losing the file.

### A capture at another rate

A network knows only the rate it was trained at, 48 kHz nearly always. Where the audio output, or an export, runs at
another, the sound is brought to the capture's rate and back (r8brain-free-src), which takes 4.6 ms at 44.1 kHz. The Amp
says so to the engine, which holds the other tracks back to match, and its editor says it under the capture's name: "Made
at 48 kHz: 4.6 ms latency".

While Low Latency is on, such an Amp is left out of what plays, as every device more than 1 ms late is
([devices.md](../devices.md)). To play a guitar through a capture then, the output has to run at the capture's rate.

### Files from strangers

A `.nam` file is JSON that anyone may have made, and the library checks little: it reads past the end of a list of
weights that is too short. So Phazite reads each file first (`CaptureFile.h`), holds every setting to a range, counts the
weights its network needs, bounds the work and the memory it may ask for, and gives the library only what it checked. It
plays WaveNet and LSTM (what the trainer makes), Linear, and several in a row; of a file that holds one amp at several
sizes, the largest. It refuses ConvNet, an older kind, because the library allocates memory in each block of it, and
several in a row that condition another network, because the library makes them no room to play in.

### On the audio thread

A model is made and warmed up on a thread of the Amp's own and handed over whole; the one playing fades out over 10 ms and
the new one in. It is never reset while it plays, which would allocate: one more is kept ready for that. A render makes
its own as it starts, so that it plays the same every time ([realtime-audit.md](../../realtime-audit.md), finding 30).

A capture is nearly all that an Amp costs: about 9 % of a core for the trainer's standard network
([performance.md](../../performance.md)). The curve between a network's layers was most of that, so Eigen works it out,
four numbers at once and as exactly as the library does.

## Its files

The capture and the cabinet are each put on the Amp or taken off as one undo step. The project keeps its own copy of both
in its Audio folder, as of any sound a device plays, so that a song moved to another computer keeps its amp. They are
saved in the device's SOUNDS as `captureFile` and `cabinetFile`; a preset carries both. A file that is missing plays as
none, and its name stays, so that putting it back is enough.

## Its editor

The two files are the device, so they take its middle, Capture over Cabinet. Each row has the file's name, on the button
that chooses another, a button that takes it off, and what the file says of itself (a capture's name, gear, maker and tone;
a cabinet's length). A file dropped anywhere on the editor goes to the row of its kind, which is outlined while it is held
there: the two kinds can't be mistaken for each other, so nobody has to aim.

Left of them, as the sound meets them first, are the Gain, large, and the Gate, with a bar of how loud the guitar comes in
against the Threshold, so that it can be set between the hum and the quietest note. Right of them is the Tone, over the
Output. It has no picture, so its parts keep their own widths, at the left, in a wide window.

## Decisions

| Decision | Why |
| --- | --- |
| Silence until the first capture is ready, not the plain guitar | A loud, dry guitar for a moment as a song opens is worse than a moment of nothing. |
| No levelling by the loudness a file states | Few files state it, so some captures would jump against others all the same; Output does it by ear. |
| No Mix | An amp is what the guitar is heard through, not something added to it; a container blends it with the dry sound where that is wanted. |
| One device for amp and cabinet | They are changed together, and most of the time heard together. |
| A file's name on the button that changes it | The name is what the row is about. Beside a Choose button of its own it would keep about a third of the row in the default dock, some eight letters. The Sampler's sound is on its button too. |
| Captures in the project's Audio folder | A folder of their own would be one more to save, clean up, version and explain for one kind of file. |

## Not built

- Presets, as Phazite ships no captures.
- `.nam` files in the browser's lists: they are dropped from the system's file manager or chosen with the button.
- Why a dropped file was refused: the message says only that it can't be played, not that it is a ConvNet or damaged.
- A tuner in the editor (the [Tuner](tuner.md) before it does this), two amps at once (containers do), pedals of its own.

## In the code

- `src/devices/amp/`: `Amp.h` (the device), `CaptureFile.h`, `Capture.h`, `NamCapture.cpp`, `CaptureStage.h`,
  `RateMatch.h`.
- `src/model/devices/internal/AmpSound.h`: its files in the song. `src/ui/devices/AmpEditor.h`: its editor.
- Tests: `tests/AmpTests.cpp`, `tests/AmpCaptureTests.cpp`, and its rows in `tests/DeviceConformanceTests.cpp`,
  `tests/RealtimeAuditTests.cpp` and `tests/FuzzTests.cpp`.
