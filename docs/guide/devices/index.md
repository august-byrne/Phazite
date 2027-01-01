---
title: Phazite's devices
description: The four instruments and 15 effects that come with Phazite, and what works the same in all of them.
sidebar:
  label: Overview
  order: 19
---

Phazite comes with four instruments and 15 effects. Add them with **+ Instrument** and **+ Effect** in [the Devices view](../mixer.md#the-devices-view) or drag them in from the browser.

## Instruments

| Device | Use it for |
|---|---|
| [Synth](synth.md) | Basses, leads, pads and effects from wavetables |
| [FM](fm.md) | Electric pianos, bells, basses, organs and drums |
| Sampler | Recordings played from the keys, and [whole instruments](../mixer.md#the-samplers-instruments) |
| Drum Sampler | Drums and other sounds on pads |

The Sampler and the Drum Sampler don't have pages of their own yet.

## Effects

| Device | Use it for |
|---|---|
| [EQ](eq.md) | Turning parts of a sound up or down |
| [Filter](filter.md) | Sweeps, wobbles and vowel sounds |
| [Compressor](compressor.md) | Evening out loudness, ducking, gating and shaping hits |
| [Multiband](multiband.md) | Compressing the lows, mids and highs apart |
| [Limiter](limiter.md) | Keeping the song's peaks under a ceiling |
| [Saturator](saturator.md) | Warmth, grit and distortion |
| [Amp](amp.md) | Playing a guitar or a bass through a real amp's sound |
| [Age](age.md) | The sound of old records and worn tapes |
| [Delay](delay.md) | Echoes |
| [Reverb](reverb.md) | Putting a sound in a room, a hall or a plate |
| [Motion](motion.md) | Chorus, flanger and phaser |
| [Time](time.md) | Half speed, stutters and tape stops |
| [Vocoder](vocoder.md) | Making a synth talk with a voice |
| [Stereo](stereo.md) | Width, mono bass and balance |
| [Tuner](tuner.md) | Tuning a guitar or another instrument |

## What works the same in all of them

- Tabs along the top choose a mode or another view. **More** shows the rest of the controls.
- Turn a knob by dragging it up or down. Click its value to type one. Double-click it to go back to where it started.
- A faint control does nothing with the settings you have now.
- Point at a control to see what it does and how far it goes.
- You can drag the handles in a picture. **Shift** makes fine steps, a double-click resets them and a right-click opens their menu. The wheel often turns one more control.
- **Presets** lists finished settings. The guide's pages name some to start from.
- Right-click a control to automate it or [move it with a modulator](../automation.md#modulators-and-macros).

## Mix

**Mix** blends an effect with the sound that comes in. The Delay and the Reverb start at 25 % and Motion starts at 50 %. The other effects start at 100 %.

An effect on a track you [send](../mixer.md#sends) to should be at 100 %. **New Track with an Effect** sets it for you.

The Limiter, the Multiband, the Amp, Stereo and the Tuner have no **Mix**.

## Low latency

Some effects look ahead, which delays the sound. Phazite delays the other tracks to match, so the song stays in time.

Turn on **Low latency** in the status bar when you play or record live. It bypasses these effects until you turn it off again. They are the Limiter, the Multiband, Age and an EQ set to **Lin**. A Compressor is one too when it ducks, or when it looks ahead by about 1 ms or more. So is an Amp with a capture [made at another sample rate](amp.md#playing-live).
