---
title: Vocoder
description: "Making another sound speak with a voice: the carrier and the controls."
sidebar:
  order: 34
---

The Vocoder makes another sound speak with a voice. Put it on the voice's track. The sound that speaks is called the carrier.

| To | Do |
|---|---|
| Sound like a robot | Load the preset **Robot Voice** |
| Turn a voice into a whisper | Load the preset **Whisper Voice** |
| Make a synth sing the words | Play chords on another track. Load the preset **Synth Choir** and choose that track beside **Track** at the top |
| Make a synth talk | The same, with the preset **Talking Synth**, which keeps every consonant clear |
| Make a voice larger or smaller | Load the preset **Formant Down** or **Formant Up** |

## The carrier

Choose the carrier at the top.

| Carrier | Sound |
|---|---|
| **Buzz** | A bright synth tone on one note. **Pitch** moves it from C3 |
| **Noise** | A whisper |
| **Voice** | The voice itself. Turn **Formant** to make it larger or smaller |
| **Track** | The sound of another track |

Mute the other track to hear it only through the voice. A muted track still feeds the Vocoder.

## Controls

| Control | Does | Range |
|---|---|---|
| **Pitch** | Sets the note of **Buzz** | -24 to +24 semitones |
| **Formant** | Makes the voice larger below 0 and smaller above | -12 to +12 semitones |
| **Unvoiced** | Adds noise for sounds like "s" and "t", so that the words stay clear | 0 to 100 % |
| **Output** | Sets the level after it | -24 to +24 dB |

The lights show how loud the voice is in each band. Drag sideways over them to move **Formant**.

**More** has the rest.

| Control | Does | Range |
|---|---|---|
| **Bands** | Sets how finely the voice is copied. Few bands sound rough and many sound like speech | 8, 12, 16, 24, 32 or 40 |
| **Low** | Sets the lowest band | 40 Hz to 1 kHz |
| **High** | Sets the highest band | 2 to 18 kHz |
| **Band Width** | Sets how much the bands overlap | 25 to 200 % |
| **Attack** | Sets how fast the bands open | 0.5 to 50 ms |
| **Release** | Sets how fast they close. A longer time blurs the words | 5 to 500 ms |
| **Brightness** | Makes the sound darker below 0 % and brighter above | -100 to +100 % |
| **Width** | Sends the bands left and right in turn | 0 to 100 % |

## Limits

- **Buzz** plays one note at a time and takes no MIDI notes. Automate **Pitch** for a tune, or use a synth on another track.
- The voice and the other track are both heard in mono.
