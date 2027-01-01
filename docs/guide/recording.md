---
title: Recording
description: Recording MIDI and audio, input levels, the count-in, takes, punching in and Capture.
sidebar:
  order: 8
---

Phazite records the notes you play on a MIDI keyboard or the computer keyboard. It also records the inputs of your audio interface. **Help > Lessons > Record Audio** walks you through a first recording.

## Before you start

Open the menu of the gear at the bottom left.

- **Audio Settings** chooses the audio device and its buffer size. An audio interface usually has the least delay through its ASIO® driver.
- **MIDI Settings** turns MIDI inputs on and off. A MIDI keyboard plays as soon as you plug it in.

**Low latency** in the status bar takes away the delay you hear while you play. It bypasses devices that look ahead, turns off delay compensation and shrinks the buffer. Turn it on before you record. Switching it during a recording can end the recording. Turn it off again to mix.

## Arm a track

The round arm switch is beside a track's power switch. It shows on the selected track and on the one under the pointer. A red dot means the track is armed.

**Tracks with an instrument record MIDI.** Select one to play it. Its arm switch lights by itself. Your keyboard stays on that track until you select another one with an instrument. Click the lit switch to play without recording.

**Tracks without an instrument or notes record audio.** Click the arm switch to arm or disarm one. The first click asks for an input. Right-click the switch for its menu:

| Item | Does |
|---|---|
| **Input** | Chooses one input or a pair |
| **Hear the input** | **While armed** and **Always** play the input through the track. **Never** is for an audio interface that plays it to you itself |
| **Arm Only This Track** | Disarms every other track |

An armed track shows its input under its name. **Arm Track** in the command search arms all the selected tracks. Projects open with nothing armed.

## Set the input level

Beside the input's name, a meter shows how loud the sound comes in. Play or sing as loud as you will in the song. Then turn the gain on your microphone or audio interface until the loudest moments stay clear of the meter's right end. The track's volume doesn't change what is recorded.

A red dot at the meter's end means that the input clipped. The distortion is in the recording then, so turn the gain down and record again. Click the dot to put it out. It also goes out when the song starts playing.

## Play through an amp

Put an [Amp](devices/amp.md) on the track to hear your guitar or bass through a real amp's sound. The recording holds the guitar as it came in, so you can change the amp later.

## Record

Press **Record** (**R**) to start and again to stop. Recording begins where playback starts. Undo takes back a whole recording. If you move the playhead, Phazite keeps what you have so far and goes on recording from the new place.

If a take goes wrong, press **Record Again** (**Alt+R**). Phazite throws the take away and records it again from where it began. You can't get back what it threw away.

The arrow beside Record opens its menu:

| Item | Does |
|---|---|
| **Record Again** | Throws away the take you're recording and starts it over |
| **Count-In** | Plays a bar of clicks before recording starts |
| **Pre-Roll** | Plays the song from two bars before, so that you come in with the music. Phazite keeps what you play from where recording begins |
| **Punch In** | Records only inside the loop ([Punching in](#punching-in)) |
| **Overdub** | Adds the notes you record to the clip already there. Turn it off to replace what you record over |
| **Quantize Recordings** | Moves the notes you record to the nearest sixteenth |
| **Record an Input on a New Track** | Adds an armed track for the input you choose |

Audio is saved as WAV files in the project's Audio folder. With **Pre-Roll**, the file also holds what came in before the clip starts. If you came in early, drag the clip's left edge out. If you add notes or an instrument to a track while it records audio, the recording goes on a new track below it.

If Phazite or your computer crashes during a recording, the recording is back when you open the project again. It can lack its last few seconds. Undo takes it out if you don't want it.

Phazite records your keyboard's pedals, wheels, knobs, aftertouch and program changes with the notes. Each keeps the MIDI channel you played it on. Plug-ins hear all of them. Phazite's own instruments don't use aftertouch yet.

**Recording Correction** in the settings shifts audio recordings by a few milliseconds. Use it if they always land early or late.

## Metronome

**Metronome** (**O**) clicks on every beat while the song plays. The arrow beside it also has **Count-In**. Each project remembers whether its metronome is on.

## Takes

Loop a range of time and record ([The loop](playlist.md#the-loop-and-the-playhead)).

- **Audio** becomes one clip with a take for each time round. The last complete take plays. Right-click the clip and point at **Take** to choose another one. The clip's tag shows which take plays.
- **Notes** from every time round go into one clip.

What you play before the loop starts becomes a clip of its own.

## Punching in

Punching in records one part again and leaves the rest alone.

1. Loop the part.
2. Turn on **Punch In** in the menu beside Record. The loop turns red in the rulers.
3. Press **Record**. What you play inside the loop replaces what was there. The edges are crossfaded.

## Capture

Phazite keeps the last 30 seconds of notes you played even when you weren't recording. **Capture** (**Ctrl+Shift+C**) turns them into a clip on the track you played.

- While the song plays, the notes stay where you played them.
- While it's stopped, the clip goes to the bar where playback starts or to the next free place on the track.
- In a song without clips, Capture also sets the tempo from your playing when it can tell.
- **Quantize Recordings** applies to captured notes too.

## Not yet

- Take lanes and comping
- Capture for audio
- Several MIDI tracks armed at once
- Hearing the input only inside the punch range
- A metronome in dotted quarters for 6/8 and similar time signatures

ASIO is a registered trademark of Steinberg Media Technologies GmbH.
