# Phazite's presets

The presets that come with Phazite (`resources/presets/<device>/<kind>/<name>.phazitepreset`) and the drum sampler's kits, whose sounds Phazite makes as it needs them ([design section 9](design.md#9-devices-containers-and-presets)). This page records what each device's presets cover, how classic instruments are recreated and named, how the presets are leveled, and how to check them. The pass of 2026-11-08 compared every instrument's presets with what the leading instruments ship and added the classic sounds producers expect; the pass of 2026-11-10 made the sounds of the example song Exodus, and what dark synthwave needs, from its measured original. The pass that began on 2026-12-25 (the owner's: drop what is useless, add what is missing, mend what is weak) made the real instruments and the real drums first, as a preset named after one has to sound like it; on 2026-12-31 it added [the genres' sounds](#the-genres-sounds), and on 2027-01-01 it went through [the synths' classic ones](#the-classic-sounds).

## What they cover

| Instrument | Presets | Kinds |
|---|---|---|
| Synth | 127 | Bass, Brass, Chords, FX, Keys, Lead, Mallets, Pad, Percussion, Pluck, Strings, Winds |
| FM | 37 | Bass, Chords, FX, Keys, Lead, Mallets, Pad, Percussion, Pluck |
| Sampler | 33 | Bass, Brass, FX, Guitar, Keys, Lead, Mallets, Pad, Pluck, Strings, Winds |
| Drum Sampler | 10 kits | Acoustic, House, Lo-Fi, 808, 909, Trap, Rhythm Box, Percussion, Synthwave, Dark Synthwave |

| Effect | Presets | Kinds |
|---|---|---|
| Age | 14 | Lo-Fi, Records, Tapes |
| Compressor | 22 | Bass, Drums, Gate, Guitar, Keys, Mix Bus, Sidechain, Transient, Vocals |
| Delay | 15 | Ambient, Clean, Creative, Rhythmic, Vintage |
| EQ | 24 | Creative, Dynamic, Linear Phase, Mastering, Mid-Side, Mixing |
| Filter | 14 | Classic, Creative, Driven |
| Limiter | 5 | Mastering, Mixing |
| Motion | 24 | Chorus, Ensemble, Flanger, Phaser |
| Multiband | 10 | Creative, Mastering, Mixing, Sidechain |
| Reverb | 19 | Halls, Plates, Rooms, Shapes |
| Saturator | 16 | Distortion, Exciter, Warmth |
| Stereo | 7 | Checks, Width |
| Time | 9 | Half Speed, Stutter, Tape Stop |
| Vocoder | 6 | Formant, Sidechain, Voices |

The kinds follow what Ableton Live, Logic, Bitwig and Arturia sort their factory sounds into: brass, strings, mallets, winds and percussion have kinds of their own rather than sitting under Lead, Pad or Pluck. Each preset's name is its own across the instruments (the FM synth's Tine E-Piano and the synth's Soft E-Piano, not two "E-Piano"), so that a search finds one thing by a name.

**Conventions:**
- **A preset stands on its own,** as what its name says, and is never made for a song (the owner, 2026-11-09: "i want all of the presets to stand on their own two feet ... rather than catering to example songs that might be swapped out whenever i feel like it"). The example songs play presets as they come and mix them: their levels, sends, sidechains and the master's chain, not a preset tuned to the song or a patch the song builds in code.
- **A bass sounds at the note played**, as on Phazite's other instruments and in the piano roll; a sub an octave down is part of the sound where the preset has one.
- **Velocity changes brightness, not only level,** where a played instrument does: plucks, keys, brass and basses close their filter for softer notes (the synth's Velocity to Cutoff or to a table's position, its base lowered so that a note at velocity 100 sounds as without it; the FM synth's and the sampler's Filter Velocity), about a quarter of an octave darker at velocity 50 than at 100 (the preset report's "Vel oct"). Not where the original doesn't: organs and the harpsichord, whose keys don't change their tone, sine basses, which have no tone to change, Square Pluck and Darksynth Bass, whose originals' velocity changes only their level, and the FM presets, whose modulators follow velocity as their originals' do (the Genesis's chip has no velocity); of these, Squelch Bass, Muted Pluck and Reed Lead close their filter for softer notes as well, about a quarter of an octave darker at velocity 50.
- **The mod wheel brings in vibrato** on most of the leads, brass and strings that don't use their LFO otherwise: on the synth, a slot from LFO 1 to the pitch at no amount, which a Mod Wheel slot on that amount raises; on the FM synth, its LFO on at no depth, to the pitch, and the wheel adds to its depth, as on the synths these come from. On most of the synth's basses, plucks and chords it opens the filter, by one to three octaves.
- **Every note on a voice of its own** (2026-11-10), in poly mode: a key played again lets the last note's tail ring under it, so a pluck, a bass or a pad played as repeated notes rings into itself for as long as its release lasts. A preset that should cut its own tail, a sub or an 808 played as a line, is Mono.
- **The synth's presets play at Quality 1x** but for 13 at 2x, whose sync, pulse width, FM or driven filter would fold back at 1x: Acid Bass, Growl Bass, Screech Bass, Slap House Bass, Sync Bass, Feedback Lead, Hard Trance Lead, Hoover, Singing Filter, Snarl Lead, Squeal Lead, Sync Lead and Electric Sitar. None needs 4x.
- **Presets are dry:** no reverb or delay inside them, which users of other libraries prefer (they turn off on-board effects first). Phazite's own effects follow the instrument.

## Naming classic instruments

The presets recreate classic instruments' sounds, but are named by their sound, not by a trademark (the research of 2026-11-08, from the USPTO's records and how other software names its presets; this isn't legal advice):

- **808 and 909** name sounds and kits ("808 Kit", "909 Ride"), as Ableton names its "Kit-Core 808" and "909 Core Kit": no registration for "808" or "909" alone was found, and dictionaries define "808" as the sound. **"TR-808", "TR-909", "TB-303" and "Roland" are never used**: Roland registered them in 2020 and 2021 for plug-ins and sound recordings, and enforces them.
- **Every other classic gets a name for its sound**, as Ableton, Logic and Bitwig name theirs: Acid Bass after the TB-303, Poly Brass after the OB-X, Lately Bass after a patch's own name on the TX81Z. [The tables below](#the-classic-sounds) name each original. Near-variants of a mark ("Moogy", "Wurli") aren't used either: Moog had Cherry Audio rename its "Minimode".
- **This page names the originals** in plain sentences, to say what a preset is after. The About box and `NOTICES.txt` say that other names of products are their owners' trademarks, named only to say what Phazite works with or what a sound is like, that Phazite isn't affiliated with their owners, and that its presets hold no recordings of their instruments (`resources/licenses/notices.json`).

## The drums

**Real drums** (the drum sampler's kits, made of measurements of a jazz drummer's kit and of hand percussion: [the drum sampler's page](design/devices/drum-sampler.md#drums-made-of-measurements), `src/devices/drums/FactoryDrums.cpp`). On 2026-12-25 they took the place of kits that were all synthesized, which a sound classifier heard as drum machines whatever they were called. The Punchy, Tight and Wide kits, three more of those, are gone.
- **Acoustic Kit:** the drums as their microphones heard them (close, overhead and room, mixed and equalized as an engineer would), each at up to four strengths: a kick, a side stick, a snare, a flam where a machine's kit has its clap, a rimshot, two toms tuned to six, a hat closed, by its pedal and half open, a crash and a ride. The hats sit a little to the right, the ride to the left and the toms across, as the audience hears them.
- **The default kit,** which a new drum sampler plays: the same drums worked on as for a record. The kick is three semitones down over a short sine sub, its first milliseconds 2 dB up and its ring 4 dB down, and clips a little; the snare and the rimshot are driven; the clap is the 909's over a snare; the toms are damped, gone in a second.
- **House Kit:** the 909's kick over a sub, its clap and snare each over a real snare, and its hats and crash over real ones, as records layer them; and where a rock kit has its toms, congas, bongos, a shaker, a tambourine and a cowbell.
- **Lo-Fi Kit:** the real kit three semitones down through an old sampler, at 12 bits and 26 kHz with its top gone from 7.5 kHz (the kick and the toms from 5), and a shaker.
- **Percussion Kit:** two congas and a muted one, two bongos, two timbales, a shaker, a cabasa, two agogo bells, a tambourine, claves, two woodblocks and a triangle.

**Drum machines** (synthesized in `src/devices/drums/DrumMachines.cpp`):
- **808 Kit:** the TR-808's sixteen voices, General MIDI's drums where it has them (kick, rim shot, snare, clap, toms, hats, cymbal) and its own where it hasn't (claves for the second snare, maracas for the pedal hat, its three congas between the toms, its cowbell for the ride). Modeled on Werner, Abel and Smith's analyses of its bass drum (DAFx-14) and cymbal (ICMC 2014), the service notes' chart of each voice's pitch and decay, and published fits to the schematic: the kick a resonator at 50 Hz, its first 3.7 ms three times as fast, then a sigh from 23 % above; the snare's resonators at 238 and 476 Hz with noise from 2.75 to 5 kHz; toms at 90, 135 and 185 Hz and congas at 185, 280 and 400 Hz, each as short as the chart says; the hats, cymbal and cowbell from its six square oscillators (205.3 to 800 Hz) through its bands (7.1 and 3.44 kHz; the cowbell's 890 Hz), with no noise in them, as the circuit has none. Its kick cuts itself (Cut Itself), as the machine's one bass drum circuit starts again with each hit.
- **909 Kit:** the TR-909's analog kick (a rounded triangle swept down to 52 Hz), snare (two triangles 1.585 apart and noise that holds, then falls), toms (three partials, 1 : 1.5 : 2.75), rim shot and clap, and its sampled hats, crash and ride as dense metal at six bits, read back at 30 kHz as its converter reads them; a snappier second snare, a pedal hat, and each tom tuned low and high.
- **Rhythm Box Kit:** the CR-78's fourteen voices and its open hat: its small kick, its hats and cymbal of ringing band-passed noise with its metallic beat (three squares through a band-pass at 5.6 kHz), its guiro's scrape, maracas, tambourine, cowbell, claves, bongos and conga. Little is published about its circuits; these follow what is.
- **Trap Kit:** what producers expect of a trap kit: a short kick over a long 808 (a sine falling an octave onto G1 over 22 ms, saturated), which cuts itself (Cut Itself) so that its notes don't pile up, a crisp snare, a layered clap, tight hats for rolls, a snap, toms, a saturated 808 cowbell as phonk plays it, a crash, and a real shaker, woodblock and tambourine.
- **Synthwave Kit** (`src/devices/drums/FactoryDrums.cpp`, from `DrumSynthesis.h`): the 80s' cheap digital drum machines as synthwave plays them, after what its producers, its tutorials and its sample packs say defines it (the research of 2026-11-09: Attack Magazine's and ModeAudio's synthwave drum guides, The Midnight's and Timecop1983's set-ups, the AMS RMX16's manual, the SDS-V's circuit; the Ableton, Sample Magic and TR-707 Synthwave packs). A LinnDrum's or an Oberheim DMX's punchy kick over a sub (a sine falling from 190 to 52 Hz, a wooden knock and a click, clipped a little), snare (175 and 320 Hz under its snares' noise from 1.5 to 9 kHz), clap (the 808's four bursts 9 ms apart, at 1.1 kHz) and rim shot (480 Hz and 1.6 kHz), each as 8-bit mu-law samples at 28 kHz, as those machines held theirs. The gated reverb of the 80s on the snares, the clap and the toms, the genre's signature: a dense, bright room that comes in over 12 ms, holds 150 to 280 ms while falling 3 dB, and is shut in 50 ms whatever the drum's own decay, as the RMX16's Nonlin programs and Hugh Padgham's gated room did (`addGatedReverb()`), 6 to 12 dB under the hit. The Simmons SDS-V's second snare and toms (`makeSimmons()`): a triangle bending down, the toms from about an octave above to 70 to 175 Hz, with noise through a four-pole low-pass sweeping down without resonance, as the SDS-V's toms have none, and a click. And the 909's and the 707's 6-bit hats and cymbals at 25 kHz, their envelope after their grit as their VCAs put it, the open hat choked by the closed and the pedal. Left out, as what reads generic 80s rather than synthwave: congas, cabasa and a booming 808 or DMX kick, and resonant "pew" toms.
- **Dark Synthwave Kit:** the natural, dark drums of darksynth and outrun, each sound fitted on Phazite's own renders to a measured drum of the kind (the drums of the example song Exodus, by XCALIBUR, CC BY), clean and full band. A short, boomed kick: a sine falling from 410 to 80 Hz in its first milliseconds, swelling in over 9 ms, held 50 ms and cut, its body through a low bell and shelf of its own, the boom an engineer's EQ gives a kick. A low snare at 148 and 170 Hz with further shell modes; a clap of five strikes through a narrow band at 1.19 kHz, a little wide; a struck-metal perc on 37, where General MIDI has its rim shot. Each rings in a room that isn't gated (`addRoom()`): dry in the middle as it is hit, then wide and darker as it falls. A flat, bright open hat held 270 ms and cut; closed hat, pedal hat and crash fitted to their measured originals; synth toms by one rule fitted to three; a second snare and a ride made in the kit's character. Balanced at the quiet ends of the rule: the snares and the clap 5 LU under the kick, the perc 8, the toms 6.5, the open hat 8, the closed hats 9.5 and the cymbals 10.5; under its kick, Sidechain Pump ducks a sound 10.5 dB.

## The effects

Each preset was played on the sounds it is for on 2027-01-01 (a kit, a kick, a snare, voices, basses, keys, guitars, pads, a mix, as loud as Phazite's own instruments play them) and measured against the sound that went in: its loudness, its bands, its peaks, its level over time, and how far it is from that sound and from its device's other presets.

**Levels.** A preset comes out about as loud as the sound went in, mostly within 2 LU on what it is for, so that switching it shows what it does and not that it is louder. Four kinds don't: what is there to make a sound louder (the limiters, the masters, the EQ's lifts); what takes a part of it away (gates, ducks, filters, tape stops); an echo, a reverb, a chorus or a phaser, 1 to 5 LU quieter at its Mix, as the sound makes room for the effect, and a flanger with much Feedback, up to 7; and what an example song plays, which keeps its level.

### Age

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Lo-Fi | Broken Player | a breakdown, an intro | a turntable that can't keep its speed, crackling hard, nothing over 6 kHz |
| Lo-Fi | Dusty Lo-Fi | a beat | dense crackle and a soft top |
| Lo-Fi | Seasick Warp | pads, keys | a slow swing of 20 cents, about every three seconds |
| Records | Clean Pressing | a mix | a new record: hardly any wow, a click now and then |
| Records | Fifties Mono | voices, horns | a mono record of the 1950s |
| Records | Old 78 | an intro | a shellac record: 250 Hz to 4.5 kHz, a loud surface and a fast wow |
| Records | Warped Record | arpeggios, keys | a bent record's fast warble, dark and narrow |
| Records | Worn Record | samples, loops | a record that has been played a lot |
| Tapes | Chewed Tape | a breakdown | a tape that has been eaten: a deep, uneven wow and holes in the sound |
| Tapes | Clean Reel | a mix, drums | a studio's tape machine, which hardly shows |
| Tapes | Tape Saturation | drums | a tape's drive alone, with no wobble and no noise |
| Tapes | VHS Tape | keys, synths | a videotape's soundtrack: nearly mono, band-limited, its pitch never still |
| Tapes | Warm Cassette | keys, a mix | a good cassette: a full bottom, a soft top, a little wow |
| Tapes | Worn Cassette | lo-fi keys and guitars | an old cassette: wow, hiss, and a hole now and then |

Warped Record is fitted to the VyNil effect on Exodus's arpeggio bus (33 rpm, warp 1, no crackle, no wear), on Phazite's renders of test signals against LMMS 1.2.2's: its wow 8.82 cents at 1.82 Hz against 8.79, its band within 1.3 dB from 63 Hz to 16 kHz, its hiss -51.2 dBFS RMS against -51.3. It leaves out VyNil's high-pass on the middle alone, its mono hiss, its third harmonic of the whole sound and its subsonic thumps.

### Compressor

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Bass | Bass Leveler | a bass | holds its notes at one level: 4:1 from -18 dB |
| Drums | Crushed Loop | a drum loop | flattened until its room pumps |
| Drums | Drum Bus Glue | a whole kit | 4:1 from -14 dB, 30 ms late, so that each hit's start stays |
| Drums | Drum Punch | a kit, a loop | lets 20 ms of each hit through and holds the rest down: 5:1 from -18 dB |
| Drums | Parallel Smash | a kit | the kit crushed, half and half with itself: its room and its ghost notes come up, its hits stay |
| Drums | Punchy Kick | a kick | lets its click through and holds its body down |
| Drums | Snare Snap | a snare | the stick first, then the ring brought up |
| Gate | Drum Gate | a tom or a kick with other drums on its microphone | shut under -28 dB; it opens 5 ms ahead of a hit, so that the hit's start is whole |
| Gate | Gated Snare | a snare in a hall | opens over -14 dB, holds for 250 ms and cuts the hall off: the 1980s' gated drums |
| Gate | Noise Gate | a voice or a guitar | closes slowly on hiss and hum, under -44 dB |
| Guitar | Strummed Guitar | an acoustic guitar | evens out its strums and leaves the pick in front of them |
| Keys | Piano Leveler | a piano | brings its loud chords and its soft notes nearer together |
| Mix Bus | Mix Bus Glue | a mix, a group | 2:1 from -14 dB with a wide knee; it doesn't hear the lows under 90 Hz, so the kick doesn't pump it |
| Sidechain | Sidechain Duck | a bed under a voice, a bass under a kick | 7.5 dB down while the other track plays, and back over 300 ms |
| Sidechain | Sidechain Full Pump | a sound that should vanish under the kick | 34 dB down at each kick, and back in 207 ms |
| Sidechain | Sidechain Pump | chords, pads and basses in dance music | 10.5 dB down at each kick, and back in 230 ms |
| Transient | Longer Ring | toms, a dry snare | turns what follows each hit up 9 dB |
| Transient | More Punch | drums | turns each hit's start up 7.5 dB |
| Transient | Softer Attack | a pick or a stick that is too sharp | turns each hit's start down 7.5 dB |
| Transient | Tighter Tail | a ringing tom, a roomy kit | turns what follows each hit down 11 dB |
| Vocals | Upfront Vocal | rap, pop | holds a voice at the front: fast and firm, with a little grit |
| Vocals | Vocal Leveler | a singing voice | evens it out gently: 3:1 from -20 dB with a wide knee, and slow to let go |

**The gates** are the compressor's curve drawn as a step. A gate closes as the gain goes down, at the Attack, and opens as it comes back, at the Release; the Hold keeps it open that long after the sound falls under the step, so that it doesn't chatter on a ringing drum. Their thresholds are for peaks, which stand 11 dB over a hiss's level and some 20 over a drum's. Drum Gate opens in half a millisecond, 5 ms ahead (its Look-Ahead), and holds 60 ms: a snare with the kick and the hats 26 dB under it on its microphone comes out whole, its ghost notes too, and the kick before it gone; a test holds its first 2 ms within a decibel and bleed at -45 dBFS more than 30 dB down. Noise Gate takes 50 dB off a hiss at -56 dBFS between a voice's phrases and nothing off the words. Gated Snare cuts a hall at a Mix of 25 to 35 % 100 to 200 ms after the snare has died away; a louder hall wants a higher step, or the Reverb's Gated Drums.

**The sidechain presets** (the Duck mode, keyed by another track: [design section 9](design.md#9-devices-containers-and-presets)) are measured by the preset report under every kit's kick on every beat at 120 BPM.
- **Sidechain Duck** follows the whole of its key, a voice's or a kit's: 7.5 dB down in 5 ms from -24 dB, held as long as the key stays over that, and back in a straight line over 300 ms. Under a short kick (the Acoustic, Dark Synthwave, Lo-Fi, Rhythm Box, Synthwave and Trap kits') it is back within 3 dB in 280 to 470 ms; under a long one (the 808's, 909's and House kits') it stays down through the beat.
- **Sidechain Pump** hears the kick's attack alone (its key's low cut at 500 Hz, which the click of every kit's kick passes and its body doesn't), so that the duck is as long under any kick: 10.5 dB down in 1 ms, held 40 ms from the hit and back over 230 ms, as the guides to dance music set it. Every kit's kick takes it all the way (the 808's, whose attack is soft, 9 dB), and it is back within 3 dB in 190 to 210 ms. It wants the kick alone as its key, a track or a pad on a track of its own; a muted "ghost" kick still feeds it.
- **Sidechain Full Pump** is the pump of the original Exodus's bass, measured on its recording: keyed like Sidechain Pump, 33.9 dB down over 10 ms, held 40 ms and back over 207. A test plays it under Exodus's kick and measures a tone against the original's bus: at its deepest at 23 ms, and back within 12, 6, 3 and 1 dB at 175, 209, 226 and 244 ms, within 0.33 dB RMS. The same test plays it as the song sets it on the arpeggio's bus (28.1 dB, held 46 ms, back over 180), within 0.12 dB RMS. All three ducks are all the way down as the kick plays, since the compressor looks ahead by its attack while it ducks, so that a note that starts with the kick doesn't click.

### Delay

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Ambient | Ambient Trails | pads, guitars | half notes from side to side that fade for a long time |
| Ambient | Ducked Throw | a voice | half notes from side to side that come up only between its phrases |
| Clean | Clean Quarter | anything | quarter notes as clear as the sound itself |
| Clean | Wide Slap | a mono sound | one echo a side, 90 ms left and 130 ms right, which widen it |
| Creative | Chorus Echo | guitars, keys | a 20 ms echo whose pitch swings by 14 cents: a chorus |
| Creative | Dub Swell | dub, techno | dotted quarters that hardly fade; turn Feedback past 100 % and they swell |
| Creative | Stutter Hold | a build-up | sixteenths for the Freeze button, which holds the last one as a stutter |
| Rhythmic | Dotted Eighth | guitars, plucks | the echo that fills in between straight notes |
| Rhythmic | Dotted and Straight | plucks, guitars | dotted eighths on the left, quarters on the right: a rhythm between them |
| Rhythmic | Ping-Pong Eighths | arpeggios, plucks | eighths from side to side |
| Rhythmic | Quarter Echo | voices, leads | quarter notes off a tape |
| Rhythmic | Triplet Echo | reggae, hip-hop | quarter-note triplets, which swing against a straight beat |
| Vintage | Dub Echo | dub, reggae | dotted quarters, dark and thin, for a long time |
| Vintage | Slapback Echo | rockabilly voices and guitars | one quick echo, after 110 ms |
| Vintage | Wobbly Tape | lo-fi keys and guitars | dark quarter notes whose pitch wavers |

Each Mix is what the effect wants as an insert, from 20 to 50 %. Dub Swell's Feedback stands at 97 %: past 100 % its echoes swell until the tape holds them, and a preset left there would ring on after the song stops. At 120 BPM the notes' echoes come at their times (Dotted and Straight's at 375 and 500 ms).

### EQ

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Creative | Amp Mid Scoop | plucks, guitars | an amplifier's tone controls: 14 dB out at 860 Hz |
| Creative | Telephone Band | a voice | a telephone: 400 Hz to 3.2 kHz |
| Dynamic | Boom Control | a bass, a kick | turns the lows down 6 dB, only while they boom |
| Dynamic | De-Ess | a voice | turns 7 kHz down, only on an "s" |
| Dynamic | Tame Harshness | voices, leads, cymbals | turns 3 kHz down, only while it is harsh |
| Linear Phase | Layer Low Cut | one of several layers | a low cut at 90 Hz that stays in phase with the other layers |
| Linear Phase | Master Air | a master | 2 dB more from 10 kHz, and nothing under 25 Hz |
| Mastering | Bright Tilt | a dull master | takes 1.5 dB from the lows and adds 1.5 dB to the highs |
| Mastering | Warm Dark Master | a master that is too bright | fuller at 215 Hz, darker from 680 Hz up |
| Mid-Side | Centre Presence | a mix | brings the voice in its middle forward |
| Mid-Side | Mono Bass Cleanup | a mix, a wide bass | everything under 120 Hz in the middle |
| Mid-Side | Wider Top | a mix, a pad | 3 dB more highs at the sides alone |
| Mixing | Acoustic Guitar | an acoustic guitar | the body's boom out, the strings forward |
| Mixing | Bass Weight | a bass | 3 dB more at the bottom, less mud, a little more growl |
| Mixing | Deep Sub Lift | a sub | 10 dB more at 29 Hz, and lifts at 124 and 262 Hz for smaller speakers |
| Mixing | Hats Cleanup | hats, cymbals | what the kick and the snare left on their microphone out, a little air |
| Mixing | Kick Punch | a kick | its thump and its click up, the box between them out |
| Mixing | Low Cut Cleanup | anything but a bass or a kick | takes the rumble under 100 Hz away |
| Mixing | Low-End Lift | a thin bass | 5 dB more under 180 Hz |
| Mixing | Mud Cut | anything muddy | 3 dB less at 300 Hz |
| Mixing | Piano Clarity | a piano | less mud, and its hammers a little nearer |
| Mixing | Room for a Voice | the keys, pads and guitars behind a voice | a dip where the words are |
| Mixing | Snare Body | a snare | fatter at 200 Hz, less box, more stick |
| Mixing | Vocal Presence | a voice | a low cut, less mud, the words and the breath forward |

The dynamic ones leave a sound that stays under their Threshold as it is: De-Ess takes 6 dB off a sibilant burst at 7 kHz at -12 and -24 dBFS and nothing at -48, Tame Harshness 4.8 dB at 3 kHz, Boom Control 5.2 dB off 60 Hz at -6 dBFS and nothing at -24. The Linear Phase ones are for where a turned phase would comb against a sound that wasn't equalized; the others play in Minimum.

### Filter

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Classic | Band-Pass Radio | voices, drums | a small radio's middle, driven a little |
| Classic | Gentle Low-Pass | anything | takes the top off from 2 kHz, with no ring |
| Classic | High-Pass Thin | a build-up | takes everything under 500 Hz away |
| Classic | Low-Pass Sweep | a build-up, a drop | closed to 800 Hz, with a ring to hear as you open it |
| Classic | Peaked High-Pass | pads, loops | takes the lows away and lifts what is just above its cutoff |
| Creative | Lo-Fi Downsample | drums, chiptune | an old sampler's rough top |
| Creative | Metallic Comb | drums, noise | rings at C5, whatever goes in |
| Creative | Phaser Filter | pads, guitars | a phaser that stands still until you move its cutoff |
| Creative | Underwater | a breakdown | everything heard from under the water |
| Creative | Vowel Talk | pads, basses | speaks a vowel; move its cutoff for the next |
| Driven | Acid Squelch | acid lines | a low-pass with a ring that squelches as its cutoff moves |
| Driven | Screaming Sweep | techno, industrial | a band-pass that screams at its cutoff |
| Driven | Self-Oscillating Sine | drones, effects | sings a sine at its cutoff, with nothing going in |
| Driven | Warm Ladder | basses, leads | an analog low-pass driven until it thickens the sound |

The Driven ones play the filter with a curve in its loop (the [Filter](design/devices/filter.md)'s Character). Screaming Sweep takes a saw at 110 Hz peaking at -6 dBFS to -0.8, 21 dB louder than the same band-pass Clean; Self-Oscillating Sine sings at -12 dBFS from silence: automate its Cutoff to play it. The Filter has no output level, so the presets that take most of a sound away come out quieter, and the ones that ring or drive it louder.

### Limiter

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Mastering | Loud Master | a master | 8 dB into a ceiling of -1 dB |
| Mastering | Transparent Master | a master | 3 dB into it, letting go slowly, over 250 ms |
| Mixing | Dense Squeeze | a layer of a mix | 8.5 dB into the ceiling, held down between notes |
| Mixing | Drum Bus Shaver | a kit | takes the tips off its hits, 4 dB in and back in 30 ms |
| Mixing | Safety Limiter | anything | touches only a stray peak over -0.3 dB |

### Motion

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Chorus | Chorus I | 80s pads, keys, basses | the Juno-60's slower chorus |
| Chorus | Chorus I + II | organs, pads | the Juno-60's two buttons pressed together: a fast, shallow shimmer |
| Chorus | Chorus II | 80s pads, keys, basses | the Juno-60's quicker chorus |
| Chorus | Doubler | a voice, a guitar | played twice, 20 ms apart |
| Chorus | Metallic Chorus | guitars, keys | a short chorus that feeds back until it rings |
| Chorus | Rotary Fast | an organ | a rotating speaker at its fast speed |
| Chorus | Rotary Slow | an organ | the same speaker turning slowly |
| Chorus | Steady Widener | leads, arpeggios | widens without being heard to move, the lows under 200 Hz left alone |
| Chorus | Subtle Width | anything | a shallow chorus for width |
| Chorus | Tape Wobble | keys, guitars | the pitch alone wavers, slowly, as an old tape's does |
| Chorus | Vibrato | keys, guitars, flutes | a player's vibrato, 5.5 times a second |
| Ensemble | Deep Swirl | a sub, a pad | four voices a side, swinging wide |
| Ensemble | Lush Ensemble | pads, strings | three voices a side with a fast shimmer |
| Ensemble | Solid Bass Chorus | a bass | wide over 150 Hz, still and in the middle under it |
| Ensemble | String Ensemble | strings, saws | a string machine's three delays |
| Ensemble | Wide Ensemble | pads, strings | six voices a side |
| Flanger | Jet Sweep | guitars, drums, a build-up | a jet passing over every two bars, the lows left whole |
| Flanger | Metallic Ring | pads, drums | a slow sweep that rings like metal |
| Flanger | Negative Flange | guitars, drums | a hollow sweep, the lows left whole |
| Phaser | Classic Phase | electric pianos, guitars | a pedal's phaser, twice a bar |
| Phaser | Deep Phase | pads, guitars | four notches, once a bar |
| Phaser | Resonant Jet | leads, noise | six notches that ring, every two bars |
| Phaser | Slow Swirl | pads | turns once in four bars |
| Phaser | Stereo Spin | keys, guitars | turns from side to side once a bar |

Chorus I and Chorus II play the Juno-60's two modes (one voice a side, its delay swept from 1.66 to 5.35 ms by a triangle at 0.513 or 0.863 Hz, the sides opposite), and Chorus I + II its two pressed together (from 3.3 to 3.7 ms at 9.75 Hz), their copies darkened above 10 kHz, a guess at what its bucket-brigade lines take. Deep Swirl is the Calf MultiChorus of Exodus's sub: four voices a side, each sweeping its own 3.5 ms of 3.2 to 13.2 ms at 0.7 Hz, 71 degrees apart, matched to the original's renders to a hundredth of a millisecond; it widens a bass's lows too, as the original does. The rotary pair is a horn that turns 20 cm round its axis, 45 and 400 times a minute: the delay swings 0.58 ms either way, and the pitch 5 cents slow and 42 fast.

### Multiband

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Creative | Parallel Squash | drums | each band crushed, half and half with the kit as it is |
| Creative | Upward Squash | synths, drum loops | brings the quiet parts up and the loud ones down, in every band |
| Mastering | Bass Heavy | a master | the lows 6 dB up, and held there |
| Mastering | Gentle Master | a master | 2:1 on what is loud, then a limiter |
| Mastering | Loud Master | a master | 2 dB into three compressors, then 6 dB into a fourth and a soft clip |
| Mixing | Bass Control | a bass | holds its lowest notes level and leaves the rest alone |
| Mixing | De-esser Split Band | a voice | turns everything over 5 kHz down on an "s" |
| Mixing | Drum Punch | a kit | lets each hit's start through in every band, then holds it down |
| Mixing | Vocal Polish | a voice | evens out its chest, its words and its breath apart, and lifts the breath |
| Sidechain | Low Duck | a bass under a kick | ducks only the lows, so that the bass keeps its growl |

Low Duck waits for a track: choose the kick's under Sidechain. At each hit, what is under 150 Hz plays 11 dB down, and is back after 0.2 to 0.3 s. It hears only 60 to 100 Hz of that track, where a kick is loud and a snare hardly is; a low tom can duck it too. A Multiband still as it came ducks what is under its own 120 Hz the same way once you choose a track for it.

### Reverb

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Halls | Ambient Wash | pads, guitars | 9 s of a dark, smeared wash behind the sound |
| Halls | Cathedral | choirs, organs | a stone nave's 7 s, dark, its top cut at 6 kHz |
| Halls | Chamber | voices, strings | an echo chamber's small, bright 1.2 s |
| Halls | Concert Hall | an orchestra, a piano | 2.4 s, 20 ms after the sound, its treble fading first |
| Halls | Endless | drones | 20 s, which the hall holds without ringing |
| Halls | Large Hall | strings, brass, leads | 3.2 s, 28 ms after the sound |
| Plates | Airy Plate | plucks, bells | 1.9 s, open, its top falling gently from 4 kHz |
| Plates | Bright Plate | voices, guitars | 1.8 s, bright and quick to come in |
| Plates | Dark Plate | basses, saws | 2 s, its top falling gently from 1.7 kHz |
| Plates | Long Dark Plate | sparse plucks | the same plate for 5.4 s, which fills the gaps between notes |
| Plates | Snare Plate | snares, claps | 1.2 s, bright, its lows cut at 300 Hz |
| Plates | Vocal Plate | a voice | 1.5 s, 40 ms after the voice, so that the words stay clear |
| Rooms | Drum Ambience | drums | 0.4 s of a small, bright room that is felt more than heard |
| Rooms | Live Room | drums, guitars | a studio's recording room |
| Rooms | Small Room | anything dry | 0.6 s that put a sound in a room |
| Rooms | Tiled Room | voices, claps | a bathroom: small, hard and bright |
| Shapes | Gated Drums | snares, toms | the 1980s' gated reverb: held for 350 ms, then cut |
| Shapes | Reverse Swell | voices, snares | swells for 1.5 s after the sound and stops |
| Shapes | Short Gate | claps, toms | a tighter gate, 200 ms long |

**Plates** (Jon Dattorro's plate, JAES 1997): Dark Plate, Long Dark Plate and Airy Plate are the CAPS Plate2x2 settings of Exodus's project: bandwidth 0.502, tail 0.3745 and damping 0.25; the tail at its longest, 0.749; and bandwidth 0.733, tail 0.363 and damping 0.21. CAPS's input bandwidth becomes the High Cut at 6 dB an octave (1.65 and 4 kHz), its damping the Damping at four times its corner, and its decay the Decay measured below 1.5 kHz; each Mix is the original's balance as an insert. Against LMMS 1.2.2's renders their early and late decay are within 15 % in every octave from 125 Hz to 8 kHz, and their colour within 0.5 dB.

**Shapes** are the Impulse space with a shape of its own: noise that rises 60 dB and stops, or that is held and cut in 5 ms. Phazite ships no recorded space: a preset that needs a sound file would carry a file, and Phazite's presets are numbers (a pack of recorded spaces is the owner's to decide).

**Their decay,** measured from an impulse (T30, broadband): Concert Hall 2.1 s, Large Hall 2.8, Chamber 1.1, Cathedral 6.0, Ambient Wash 7.6, Endless 17 s in the 30 s measured, the plates 0.95 to 5.0 s, Small Room 0.5 and Drum Ambience 0.4. The halls come out 11 to 16 % under their Decay, which their lows keep, the treble falling first.

### Saturator

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Distortion | Bit Crush | drums, chiptune | six bits |
| Distortion | Dirty Drums | drums | the kit clipped hard, half and half with itself |
| Distortion | Fuzz | basses, leads, guitars | clips the wave almost square, at one level however softly it is played |
| Distortion | Hard Clip | drums, leads | clips its peaks off |
| Distortion | Overdrive | keys, organs, guitars | an amplifier turned up: warm, rounded and a little dark |
| Distortion | Wave Fold | basses, drones | folds its peaks back down |
| Exciter | Gentle Sheen | a master | 3 dB of new highs over 10 kHz |
| Exciter | Saturated Highs | arpeggios, synths | drives everything over 2.6 kHz and lifts it |
| Exciter | Snare Crack | snares, claps | 5 dB of new bite over 4 kHz |
| Exciter | Top End Restore | an old or a dull recording | makes highs where there are none |
| Exciter | Vocal Air | a voice | 5 dB of new breath over 7 kHz |
| Warmth | 808 Grit | an 808, a sub | harmonics that a small speaker can play |
| Warmth | Bass Warmth | a bass | drives only what is under 200 Hz, and leaves the top as it came |
| Warmth | Subtle Drive | anything | rounds the peaks, and little else |
| Warmth | Tube Glow | voices, keys | a tube's even harmonics |
| Warmth | Warm Tape | drums, a mix | a tape's softer peaks and softer top |

Saturated Highs is fitted to the Calf Exciter on Exodus's arpeggio (scope 2.1 kHz, harmonics 8.07, amount 1.44, blend 0). Auto Gain is on, so that a louder Drive isn't a louder sound, but in Fuzz, which plays as loud whatever goes in.

### Stereo

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Checks | DC Filter | a recording that sits off its middle line | brings it back to the middle line |
| Checks | Mono Bass | a mix, a bass | the lows under 150 Hz in the middle |
| Checks | Mono Check | a mix | what a phone or a club hears |
| Checks | Swap Sides | anything | left is right |
| Width | Mono to Stereo | a mono sound | spreads it to both sides, and adds up to itself in mono |
| Width | Narrow Image | a sound that is too wide | half as wide |
| Width | Wide Stereo | pads, a mix | half as wide again, its bass kept in the middle |

The Checks are one switch each, for checking or mending a mix. Mono Check makes left and right one (correlation 1.00), Narrow Image takes noise correlated 0.49 to 0.84, Wide Stereo to 0.39. Each leaves the level as it is, but for Mono to Stereo, up to 1.6 LU louder.

### Time

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Half Speed | Half-Time Bars | drum breaks, loops | each bar's first half over the whole bar, an octave down |
| Half Speed | Slow Triplets | loops, pads | half notes at two thirds of the speed, a fifth down |
| Stutter | Bar Starts | loops | each bar's first beat four times |
| Stutter | Falling Repeats | the end of a phrase | sixteenths that fall an octave each half bar |
| Stutter | Rising Repeats | a build-up | sixteenths that climb an octave through each bar |
| Stutter | Sixteenth Repeat | loops, voices | each beat's first sixteenth four times |
| Tape Stop | Quick Spin Down | a fill | stops within 120 ms |
| Tape Stop | Slow Power Down | the end of a song | holds its speed, then sinks to a stop over a bar |
| Tape Stop | Tape Stop | a break | stops evenly within 400 ms |

Each is at a Mix of 100 % with Engage on, and never louder than what comes in: its repeats and loops are what came in, crossfaded (`tests/TimeTests.cpp`).

### Vocoder

| Kind | Preset | What it is for | What it does |
|---|---|---|---|
| Formant | Formant Down | a voice | a bigger person, at the same pitch |
| Formant | Formant Up | a voice | a smaller person, at the same pitch |
| Sidechain | Synth Choir | a voice, with chords on another track | the chords sing the words, softly |
| Sidechain | Talking Synth | a voice, with a synth on another track | the synth speaks the words, every consonant clear |
| Voices | Robot Voice | a voice | a robot on one note |
| Voices | Whisper Voice | a voice | whispers it |

The Formant ones move a voice's formants by 5 semitones and leave its pitch and its level. The Sidechain ones wait for a track: choose the one whose sound should speak beside Track.

### None for the Amp and the Tuner

The Amp's sound is the capture and the cabinet you load, and Phazite comes with neither. The Tuner changes no sound, and its one setting, the Reference, is a number typed in. `tests/FactoryPresetTests.cpp` holds both to none.

## The classic sounds

What a synth is asked for, whatever the genre; what single genres are made with [comes after](#the-genres-sounds). On 2027-01-01 the weak ones were made anew, and doubles, first drafts and the drums that a kit plays better were taken out. Where a sound is after a known instrument, its row names it.

**Basses:**

| Preset | Where it is played | What it is |
|---|---|---|
| Acid Bass | acid house, techno | a saw through a driven filter that rings; a harder note is an accent, and a note over a held one slides, as on a TB-303 |
| DCO Bass | 80s pop, synthwave | a saw and a pulse over a square sub, a Juno's |
| Distorted 808 | trap, drill, phonk | falls into its note as an 808 does, driven hard; the grit clears as the note dies away |
| Growl Bass | dubstep | a sine an octave up tears its wave open on every quarter note |
| Ladder Bass | funk, hip-hop, rock | two saws and a square sub into a driven filter, a Minimoog's |
| Mono Bass | electro, acid house | a square and its sub that snap shut, an SH-101's |
| Neuro Reese | neurofunk | twelve detuned voices on every note, through a phaser that turns once a bar |
| Octave Bass | disco, Italo disco | two saws an octave apart |
| Pedal Bass | rock, film music | dark and slow to die away, for long notes, a Taurus's |
| Pluck Bass | deep house | a soft saw over a sine an octave down; its filter rings, and is shut within a tenth of a second |
| Reese Bass | drum and bass, UK garage | ten saws on every note, beating against each other under a dark filter |
| Riddim Bass | riddim | a square over a folded wave an octave down, struck open in quarter-note triplets |
| Slap House Bass | slap house | a wave bent by a sine two octaves up as each note starts, driven, over a sine sub |
| Sub Bass | everywhere | a sine, with a little of a triangle on the same note for speakers that have no lows |
| Synthwave Bass | synthwave | two saws an octave apart with a sine sub of their own, made to be pumped by a sidechain |
| Talking Bass | dubstep | vowels that move with every quarter note |
| Wobble Bass | dubstep | a saw over a square an octave down, its filter opening and closing in quarter-note triplets |
| 16-Bit Bass (FM) | games, synthwave | a Genesis game's bass |
| FM Bass (FM) | 80s pop, house | a sine bent by another at three times the note, with a tick at its start |
| Lately Bass (FM) | 90s house, new jack swing | the TX81Z's LatelyBass |
| Squelch Bass (FM) | funk, electro | a saw bent by a sine, beside a plain sine, through a filter that squelches on each note |
| Sub Pluck (FM) | deep house, R&B | a sine that falls an octave into its note in 30 ms |

**Leads:**

| Preset | Where it is played | What it is |
|---|---|---|
| Chip Lead | games, chiptune | a games console's thinnest pulse, with a square an octave up and a vibrato that comes late |
| Duo Lead | funk, progressive rock | a saw and a pulse an octave up through a filter that rings, an Odyssey's |
| Fat Lead | rock, funk, hip-hop | six saws and a sine an octave down through a driven filter, a Minimoog's |
| Fifth Lead | rave, trance | a power chord on one key |
| Glide Lead | West Coast hip-hop | a whistle that slides for a fifth of a second into each note |
| Hoover | rave, hardcore | pulses that never stand still, seven voices of them, swooping up an octave into the note, an Alpha Juno's |
| Hypersaw Lead | trance, festival house | eight saws on every note, and eight more an octave up |
| Scream Lead | industrial, electro | two squares and two saws driven into a filter that rings, an MS-20's |
| Singing Filter | electro, film music | the filter alone: it rings so hard that it sings the note, with a vibrato that comes late |
| Square Lead | synth-pop, film music | two squares an octave apart, a little muffled, with a vibrato that comes late |
| Sweep Lead | electro, techno | a saw and a square a twelfth up under a filter that sweeps down on every note |
| Sync Lead | 80s rock, synth-pop | a synced saw that tears less and less over a second, a Prophet-5's; the wheel tears it again |
| 16-Bit Lead (FM) | games | a Genesis game's lead |
| 80s Lead (FM) | 80s pop | three modulators on one sine: hard, bright, and held |
| Reed Lead (FM) | film music, jazz | a reed: the note and its third harmonic, brighter as the breath comes |

**Chords and plucks:**

| Preset | Where it is played | What it is |
|---|---|---|
| Chord Stab | house, synth-pop | a saw and a pulse over a square sub that close within a third of a second |
| Comb Pluck | ambient, trance | a burst of noise through a comb filter tuned to the note: a string, plucked |
| Future Chord | future bass | eight voices on every note that swell with each quarter note |
| Future Pluck | future house, festival house | the harmonics fall away from the top down, with the filter left open |
| House Stab | 90s house | six saws on every note, through a band-pass that closes at once |
| Lo-Fi Pluck | lo-fi hip-hop | a dull triangle and a sine an octave up, wavering a little; the wheel deepens it |
| Synthwave Arp | synthwave | saws in two octaves that close on each note |
| Trance Pluck | trance | seven saws on every note, and seven more an octave up, closing within a third of a second |
| Glass Pluck (FM) | pop, house | one modulator rings three sines: the note, its octave and the twelfth |
| Muted Pluck (FM) | pop, funk | two saws whose filter closes as a palm does on a string |

**Pads, strings and brass:**

| Preset | Where it is played | What it is |
|---|---|---|
| Choir Pad | film music, ambient | saws that sing an O; the wheel moves the mouth from U to A |
| Dark Pad | film music, downtempo | a wave between triangle and saw over a saw an octave down, that opens over two seconds and drifts |
| Drone | film music, ambient | saws over their octave below and a breath of noise, for one long note; the wheel stirs it |
| Evolving Pad | ambient | a choir of spectra and a vowel that each change at a pace of their own |
| Harmonic Pad | ambient, trance | harmonics come in one after the other while a chord is held |
| Lo-Fi Pad | lo-fi hip-hop | as an old sampler plays a pad: crushed, and wavering |
| Poly Pad | synth-pop, film music | two saws that drift, a Prophet-5's |
| PWM Pad | synth-pop, ambient | pulses that begin still and come to move, a Juno's |
| Spectral Drone | film music | spectra over a vowel an octave down, in air |
| Sweep Pad | trance, ambient | saws in two octaves under a ringing filter that takes two seconds to open and three to close |
| Trance Gate | trance | a pad cut into sixteenths |
| Warm Pad | everywhere | a triangle with a saw's edge and a pulse, six on every note, each drifting on its own |
| Glass Pad (FM) | ambient, new age | two sines an octave apart, bent by others at three and five times the note that come in late |
| DCO Strings | 80s pop, synthwave | a saw and a pulse that moves slowly, seven on every note, a Juno's |
| String Machine | disco, dream pop | saws in two octaves, three on every note, a Solina's |
| Brass Stab | funk, house | saws in two octaves whose filter opens and is nearly shut again within half a second |
| Cinematic Brass | film music | saws that take half a second to open, a CS-80's |
| Poly Brass | 80s pop and rock | wide saws that open at once and stay, an OB-X's |

**Keys and organs:**

| Preset | Where it is played | What it is |
|---|---|---|
| Digital Keys | 80s ballads, R&B | an FM electric piano with a tick at its start, moving from side to side |
| Drawbar Organ | gospel, rock, house | sines at 16', 8' and 4', the same however a key is struck; the wheel brings in a vibrato |
| Flute Organ | sacred music, ambient | flute stops at 8', 4' and 2', a pipe each, a few cents off each other, with a breath |
| Poly Keys | synth-pop, funk | a saw and a pulse that close while they are held |
| Soft E-Piano | lo-fi hip-hop, R&B | a sine with a bell at its start and a bark for a hard key; the wheel brings in a tremolo |
| Clav (FM) | funk | thin and biting: its second and third harmonics loud, its filter closing at once |
| House Organ (FM) | 90s house | a click, an octave and a hollow body, the M1's Organ 2 |
| Tine E-Piano (FM) | 80s ballads, R&B | the DX7's E.PIANO 1 |

**Bells, drums and effects:**

| Preset | Where it is played | What it is |
|---|---|---|
| Glass Bells | ambient, film music | a hollow bell with a second, out of tune with it, that is gone in under a second |
| Bell (FM) | film music, new age | a modulator at 1.4 times the note, as John Chowning found a bell |
| Tubular Bells (FM) | film music | the DX7's |
| Log Drum (FM) | amapiano | a sine that falls ten semitones into its note, with a knock of wood |
| Electronic Tom | 80s pop | falls an octave into its note: a sine, with a saw and a little noise |
| Sine Kick | house, techno | a sine that falls three octaves into its note, tuned by the key |
| Noise Downlifter | everywhere | saws and noise that sink for four seconds |
| Noise Riser | everywhere | saws and noise that open for eight seconds |
| Pitch Riser | everywhere | rises two octaves and brightens for eight seconds |
| Random Bleeps | techno, ambient | another note on every sixteenth |
| Zap | electro, techno | falls four octaves and is gone in under half a second |

Five more, and the Sampler's Wide Saw Pluck, are dark synthwave's (below).

**The Sampler's,** of Phazite's drums and its Wide Saw (below):

| Preset | Where it is played | What it is |
|---|---|---|
| 808 Glide | trap, drill | an 808 that rings for up to 3 s while its key is held, sliding where notes overlap |
| 808 Punch | trap, pop | a short 808 that opens with a knock |
| Lo-Fi 808 | phonk, lo-fi hip-hop | an 808 through an old sampler |
| Cowbell Lead | phonk | a cowbell, tuned, across the keys |
| Reverse Crash | everywhere | a real cymbal backwards, 2 s long: start it a bar before the drop at 120 BPM |
| Wide Saw Pad | ambient, trance | saws spread in pitch and from side to side, opening slowly |
| Wide Saw Strings | pop, trance | the same, as a string machine plays |

**Where their settings come from:**
- **From an instrument's own data,** decoded and converted as Dexed's engine (msfa) and ymfm work them out: Tine E-Piano and Tubular Bells from the DX7's ROM1A, each its six operators made four; Lately Bass from the TX81Z; 16-Bit Bass and 16-Bit Lead from the first zone of Sonic on the Genesis. A modulator's index is its level squared times 4π, a DX7 output level OL is a level of 2^((OL - 99) / 16), and the DX7's feedback FB is 2^(FB - 7).
- **From what is known of one:** the Juno's three from the 56 factory patches of the Juno-60, as the Hera emulator reads them; Poly Pad and Sync Lead from Sequential's own recipes for the Prophet-5; Hoover from the Alpha Juno's factory patch sheet; Acid Bass from Open303's model of the TB-303; the supersaws from Adam Szabo's analysis of the JP-8000; and the other analog instruments' from Gordon Reid's Synth Secrets.
- **From what synthwave's producers teach:** Synthwave Bass and Synthwave Arp, after Reverb Machine's dissection of Kavinsky's Nightcall, and the lessons of Roland, Syntorial, MusicRadar, Eight Fifteen and ModeAudio on such basses and arpeggios.
- **From a search** (2027-01-01): the 34 made anew, or new, that day. Around a design for each, an instrument's from the settings above, about a hundred versions within set limits were played on a phrase of its kind and judged by three models that listen: how enjoyable it is, how well made, and how much it sounds like its words. The models like what is dark, soft and steady, so each was then read and held to its name by hand: a gate has to gate, and a sweep to sweep. They are Acid Bass, Distorted 808, Growl Bass, Ladder Bass, Mono Bass, Neuro Reese, Pluck Bass, Reese Bass, Riddim Bass, Slap House Bass, Talking Bass, Wobble Bass and FM Bass; Chip Lead, Fat Lead, Glide Lead, Hoover, Scream Lead, Square Lead and Sync Lead; Future Chord, House Stab and Trance Pluck; Dark Pad, Drone, PWM Pad, Sweep Pad, Trance Gate and Warm Pad; DCO Strings, Brass Stab, Cinematic Brass and Poly Brass; and Clav.

**Sounds made from their spectra** (the sampler's Wide Saw, made by `src/devices/dsp/SpectralLoop.h`, Paul Nasca's PADsynth algorithm): a saw's harmonics (1/n) of A3, each spread into a Gaussian band with a power standard deviation of 4.8 cents, the same in cents at every harmonic, with random phases from a fixed seed, made into one seamless 5.5 s loop by one inverse FFT; the right side is the loop from half-way round, so the two sides are unrelated. It is the saw ensemble of ZynAddSubFX's PADsynth as XCALIBUR's Exodus plays it, without the beating of detuned oscillators. Its presets loop the whole sound from a random place at each note (Start Random 100 %): Wide Saw Pluck, Exodus's glassy pluck: a 12 dB low-pass at 5 kHz at velocity 100, 0.76 octave darker at 50 (Filter Velocity 48 %, ZynAddSubFX's law at the song's settings), and an attack and a decay to silence that halve with each octave up (Key Time 100 %; 19 and 272 ms at A4), within 1.2 dB RMS of the original's envelopes on the song's ten keys; Wide Saw Pad, which opens over 2.5 s and breathes with a slow LFO on its low-pass; and Wide Saw Strings, a string machine's ensemble. Every note differs by about 1.7 dB, so each is leveled on the worst of 200 to 300 draws: the tests' chord stays at or under -3 dBFS whatever it draws.

## Dark synthwave, after Exodus

Made on 2026-11-10 from XCALIBUR's Exodus, an example song: each of its parts was rendered alone from its LMMS project by LMMS 1.2.2, its recording was separated into stems by BS-RoFormer and MDX23C DrumSep, and each preset was fitted, on Phazite's own renders, to the original's measured settings. They are the song's sounds as presets for dark synthwave and outrun, each named by its sound and standing on its own; the song plays them as they come and only mixes them.
- **Drums:** the Dark Synthwave Kit (above).
- **The rolling bass:** Darksynth Bass (FM), a saw at three times the note phase-modulated by a sine a tempered fourth above it and by a parabola built from triangles at three times the note (from half a turn) and six times, the saw starting at 320.4 degrees, so that its spectrum is a harmonic series on the note with the root strongest (0.7 dB RMS from the original's partials), falling as the original's (1 - t/184 ms)² does; and Low-End Lift (EQ: a low shelf at 181 Hz, +5.4 dB, and a bell at 290 Hz, +2.9 dB), its 10-band EQ's lift under 160 Hz within 1 dB.
- **The sub:** Slow Sweep Bass (Synth), its TripleOscillator: two saws 5.5 cents apart, both starting in phase with every note, under a 12 dB low-pass at Q 2 that closes from about 5.4 kHz to 155 Hz over 8.24 s, so that each held chord sinks from bright to dark, the saws beating once a note; velocity and the mod wheel open it. Through Deep Swirl (above) and Deep Sub Lift (EQ: bells at 29 Hz, +9.7 dB; 124 Hz, +4.3 dB; and 262 Hz, +6.7 dB), the original's +9 dB at 25 to 37 Hz.
- **The arpeggio, four layers:** Square Pluck (Synth), a bare square (a 50.5 % pulse), unfiltered and mono, falling to silence over 100 ms, as Exodus's BitInvader plays it, into Long Dark Plate; Wide Saw Pluck (Sampler, above) into Dark Plate; Octave Supersaw Pluck (Synth), its ZynAddSubFX layer of saws at one, two and four times the note, an octave under the others: one saw whose eight copies the unison's Two Octaves stack puts on the note and one and two octaves up, 19 cents apart, each drifting up to 18 cents on its own way, so that its beating never repeats, falling to silence over 408 ms, open at full velocity and darker for softer notes by Zyn's law, through Dense Squeeze (Limiter: 8.5 dB into a -0.4 dB ceiling, with a release of 250 ms that holds its reduction between notes, as Calf's limiter does there), Saturated Highs (above), Drum Bus Shaver and Dark Plate; and Sparkle Pluck (FM), two triangles, one phase-modulated 1 : 1 by a third, under a low-pass whose envelope falls from 8.2 kHz as the original's does (+22.6 semitones over 456 ms from 2233 Hz), through Amp Mid Scoop (EQ: an amplifier's tone stack, a scoop of 14.4 dB at 860 Hz with a lift under 260 Hz, within 0.3 dB of the original's) and Airy Plate, which an LFO pans slowly.
- **The plates:** Dark Plate (2 s) on the bass's bus and on the wide saw and the supersaw, Long Dark Plate (5.4 s) on the square, which fills the gaps between its notes, and Airy Plate (1.9 s) on the sparkle, each an insert before its bus, so that its tail pumps and warbles with it.
- **The mix:** Sidechain Full Pump (above) on the bass's bus, and on the arpeggio's less deep and a little shorter; Warped Record (above) on the arpeggio's; and the master's Warm Dark Master (EQ: a low shelf at 215 Hz, +3.8 dB, a cut of 5.2 dB at 100 Hz, Q 4.8, and two high shelves of -4.3 dB at 680 Hz and 10.3 kHz: the original's CAPS EQ and DJ EQ together, within 0.6 dB RMS over 25 Hz to 16 kHz), Peaked High-Pass (Filter: 12 dB at Q 1.33, a 3 dB peak above its cutoff, as the GLAME Butterworth's) and Gentle Low-Pass (Filter: 12 dB at Q 0.71, with no peak), whose cutoffs the song sweeps.

## The genres' sounds

Added on 2026-12-31, asked for by the owner: the synth sounds that the genres of Phazite's sample packs are made with and that Phazite lacked, 57 for the synth, 18 for the FM synth and one for the sampler. Fifteen genres were read up on, from house to film music, in what is written about how their songs are made; where a preset here already was the sound (Hoover, Reese Bass, Hypersaw Lead, Log Drum...), none was added, and none of the earlier presets changed. As all presets, they are dry: the echo or the hall that a style puts on a sound follows the instrument.

**Basses:**

| Preset | Where it is played | What it is |
|---|---|---|
| DnB Roller | drum and bass | a vowel and a square over a sine sub, both opened and closed by a half-note LFO; it glides between held notes |
| Foghorn Bass | drum and bass | a dark saw that slides up into its note, opens within 30 ms and closes over seconds |
| Screech Bass | jump-up, dubstep | a synced saw two octaves up, driven, over a sine at the note; the wheel makes it scream higher |
| Speed Garage Bass | speed garage, UK garage | the warp: a note slides up a fifth in 100 ms while its filter opens by four octaves |
| Hollow Bass (FM) | UK garage, bass house | a sine moved by another an octave up, hollow, that goes round as the note falls |
| Organ Bass (FM) | house, UK garage | three drawbars and a click that is gone in 70 ms |
| Donk (FM) | scouse and hard house | a wooden knock: two pairs whose modulators die within a quarter of a second, falling an octave into the note in 18 ms |
| Elastic Bass (FM) | future house | every note slides from the last; modulators at a half, 1 and 5 times the note |
| Metallic Bass (FM) | bass house, future bass | its metal, 6 times the note, comes after the note has begun |
| Sync Bass | bassline house | a synced square whose filter and sync snap shut together |
| Grime Square | grime | a bare square that glides between held notes |
| Yoi Bass | dubstep | one note says its name: the vowel goes from I to O and back |
| Machine Gun Bass | tearout dubstep | a growl cut into sixteenths |
| Reverse Bass | hardstyle | swells for 190 ms and stops dead, for the gaps between the kicks |
| Offbeat Bass | trance | a saw, a pulse an octave up and a sine sub, closing on each note |
| Psy Bass | psytrance | a saw closed within a tenth of a second, so that three fit between two kicks |
| Rumble Bass | techno | a low sine and dark noise that swell in each beat, as a kick's long reverb does |
| Industrial Bass (FM) | industrial techno, EBM | rough: modulators at 1.5 and 2.01 times the note, one with feedback |
| Pumping Saw Bass | future bass | wide saws that duck on every beat by themselves |
| Laser Bass | synthwave | touch throws its filter open: a soft note is a plain bass, a hard one a shot |
| Gliding Funk Bass | P-funk, G-funk | three voices of a saw and a square an octave down, each note sliding into the next |
| Auto-Wah Bass | funk, disco | the filter opens and closes on each note, further for a harder one |
| Ostinato Bass | film music, Italo disco | short sixteenths; the wheel opens them over a scene |

**Leads:**

| Preset | Where it is played | What it is |
|---|---|---|
| Rage Lead | rage, trap | wide driven saws that fall by an octave as the key is let go; the wheel cuts them into eighths |
| Squeal Lead | Dutch house | a saw and a square that shake 20 times a second and glide, for high notes |
| Snarl Lead | drum and bass | a saw and a pulse three semitones under it, driven, thinning out as the note ends |
| Purple Lead | purple sound, wonky | a saw and a square 14 cents apart, sliding, with a late vibrato |
| Siren Hoover | techno, hardcore | swoops up an octave, stays, and falls when the key is let go |
| Melodic Techno Lead | melodic techno | saws in octaves, a little phase-modulated, with a late vibrato |
| Goa Lead | Goa trance | a saw through a resonant band-pass that sweeps down two octaves on each note |
| Psy Lead (FM) | psytrance | modulators at 3 and 7 times the note, stirred 14.5 times a second; it bends by an octave |
| Twang Lead | trance | a plucked lead to be bent as a guitar is |
| Hard Trance Lead | hard trance, dance trance | a saw driven hard, with a square an octave under it, short enough for repeated sixteenth notes |
| Big Room Lead (FM) | big-room house | a wooden knock with a pitch, falling an octave into it in 22 ms |
| Vowel Chop | future bass | a short vowel, sliding between notes; the wheel closes its mouth |
| Talking Lead | funk, G-funk, R&B | a talk box: the wheel moves the mouth from U to I |
| Whistle Lead | house, West Coast hip-hop | a sine and breath that slide up into each note |
| Synthwave Lead | synthwave | two saws 12 cents apart |
| Feedback Lead | synthwave, 80s rock | the synth that plays the guitar solo: a synced pulse driven hard, a sine an octave up growing under a held note as feedback does |

**Chords, keys and winds:**

| Preset | Where it is played | What it is |
|---|---|---|
| Rave Stab (FM) | techno, rave, house | a minor chord on one key, falling three semitones into place |
| Chord Swell (FM) | UK bass, house | a minor chord on one key, each note swelling into the next |
| Dub Chord | dub techno | a short, muffled stab for chords, its filter drifting, made for a long echo |
| Wobble Chord | future bass | a supersaw whose filter and level move in eighth-note triplets |
| Chillsynth Chord | chillsynth, lo-fi | saws and a triangle an octave down, wavering as worn tape does |
| Orchestra Hit | hip-hop, techno, R&B | saws in minor thirds and octaves with a thump of noise |
| Jazz Organ (FM) | soul, jazz, gospel | three drawbars, the percussion on the third harmonic gone in a quarter of a second, and a light vibrato |
| Combo Organ | 60s rock, cumbia | a transistor organ: a square and a triangle with a quick vibrato |
| Reed E-Piano (FM) | soul, R&B, lo-fi | barks when hit hard, with a tremolo |
| Harpsichord Stab (FM) | techno, rave | a harpsichord as an old sampler plays it, its filter closing |
| Accordion | cumbia, vallenato, folk | two reeds an octave apart, a few cents off |
| Felt Piano (Sampler) | film music, lo-fi | [Phazite's measured piano](#real-instruments) behind felt |
| Melodica | dub, reggae | a reed through a small body |
| Tape Flutes | trip-hop, psychedelic pop | flutes on tape that wander and fade |
| Didgeridoo | film music, psytrance | a drone whose mouth moves with the song's tempo |

**Strings, plucks, mallets and percussion:**

| Preset | Where it is played | What it is |
|---|---|---|
| Marcato Strings | reggaeton, film music, disco | an ensemble's short strokes, harder for a harder key |
| String Cluster | film music | strings a semitone apart that never settle; the wheel makes them glare |
| Pizzicato | 90s dance, R&B | plucked strings: the first two harmonics and a brush of noise |
| Skipping Organ (FM) | UK garage | a short organ pluck with a click |
| Hypnotic Pluck | techno | a triangle through a filter that takes 14 s to move |
| Flute Pluck | tropical house | a breath and a rounded tone |
| Workstation Pluck | R&B and hip-hop around 2000 | between a clavinet and a guitar: two pulses, no movement |
| Electric Sitar | Philly soul, R&B | a narrow pulse, driven, its buzz moving down the string |
| Short Bell (FM) | techno | a small bell, a tritone in its overtones |
| Music Box (FM) | film music, lo-fi, trap | a comb's tooth: partials at 1, 6.27 and 17.55 times the note |
| Hard Log Drum (FM) | amapiano | the log drum's harder cousin |
| Talking Drum | Afrobeats, highlife | bends up as hard as it is hit; the wheel bends it too |

**Effects:**

| Preset | Where it is played | What it is |
|---|---|---|
| Braam | trailers | brass-like saws that open to a roar |
| Trailer Boom | trailers | a hit that falls nearly two octaves into a sub |
| Sub Drop | dubstep, trailers | a sine that falls an octave and a half in two seconds |
| Endless Riser | film music, trance | rises for as long as it is held: octaves of a saw through one band, as Roger Shepard's tones |
| Power Down | film music | everything stops: three octaves down in two seconds |
| Alarm Siren | trap, trailers | a slow siren far away |
| Dub Siren | dub, reggae, dubstep, grime | a pulse swept upward four times a second; the wheel changes the sweep into two tones |
| Air Horn | dancehall, reggaeton, hip-hop | two horns a third apart that push up into their note |
| Random Filter | psytrance, techno | a saw whose band jumps on every sixteenth |
| Waterphone (FM) | film music | bowed metal: partials at 1, 2.41, 3.86 and 5.27 times the note, wandering |

Their settings follow published recipes where there are any: Attack Magazine's (the roller, the foghorn, the drum and bass lead, the garage and organ basses, the grime square, the techno rumble, the dub chord, the rave and organ stabs, the hypnotic pluck, the techno bell, the laser bass, the funk bass after "Flash Light", the dub siren), MusicRadar's (the warp bass, the chord on one key, the bassline patch, the trance bass, the siren hoover, the big-room knock, the pizzicato, the trailer boom), Bonedo's (the donk, the one-word bass, the psytrance bass, lead and random filter), Syntorial's (the bent trance lead, the chillsynth chord), EDMProd's (melodic techno, synthwave, vocal chops) and Sound On Sound's (organs, the talk box, the hard trance lead). The rest are set from descriptions of the sound. Accordion, Melodica and Pizzicato were set beside recordings of the real ones, harmonic by harmonic. A muted trumpet and a bright house piano were tried and left out: the first didn't sound like one, and the second was Piano through a high-pass filter.

## Real instruments

Twenty-three real instruments come with Phazite as measurements, no recording and no download ([the sampler's page](design/devices/sampler.md#instruments-made-of-measurements)), each as a preset of the Sampler.

**Plucked and struck:** Nylon Guitar, Acoustic Guitar (with steel strings) and Electric Guitar (Guitar), Piano and Harpsichord (Keys), Upright Bass and Electric Bass (Bass), Harp (Strings), and Vibraphone, Marimba, Xylophone, Glockenspiel and Kalimba (Mallets). Five took the place of FM presets: Vibraphone, Marimba, Kalimba and Harpsichord, and Nylon Guitar that of Nylon Pluck. A sound classifier (AudioSet's labels) took the FM Vibraphone for a synthesizer, Nylon Pluck for a harpsichord, and heard no instrument it knew in the FM Marimba and Kalimba. It is as sure of the new ones as of the recordings they are measured from (in brackets): a harp 0.91 (0.93), a double bass 0.77 (0.80), a piano 0.69 (0.67), a vibraphone 0.67 (0.52), a guitar 0.63 (0.62), a marimba or xylophone 0.33 (0.34). Of these only the harpsichord is short of its recording, 0.54 (0.72); the FM one was at 0.02.

The Acoustic and the Electric Guitar and the Electric Bass came on 2027-01-02, measured from the recordings of two of Phazite's own packs, Phazite Guitars and Phazite Basses. In chords the classifier is as sure of a guitar as in the recordings: 0.77 (0.74) for the acoustic one and 0.79 (0.72) for the electric one. In a single line it is less sure, in the recordings too: 0.17 (0.16) and 0.51 (0.59). The Electric Bass is short of its recording: a bass guitar at 0.58 (0.73). The electric guitar was recorded without an amplifier. The clean one it has is Phazite's own, put on its recordings in the pack.

**Bowed and blown,** which hold for as long as the key: String Section (Strings); Flute, Clarinet, Oboe and Tenor Saxophone (Winds); Trumpet, French Horn, Trombone and Brass Section (Brass); Pipe Organ (Keys). They took the place of the FM synth's String Section, Warm Strings, Flute and Brass, which were heard as a synthesizer, a clarinet and a keyboard. The same classifier hears a trumpet 0.92 (its recording 0.90, the FM Brass 0.08), a flute 0.91 (0.94, the FM Flute 0.13), a saxophone 0.86 (0.76), a clarinet 0.72 (0.47), a French horn 0.63 (0.75), a violin in the strings 0.61 (0.57, the FM String Section 0.01), an organ 0.57 (0.64), and a trombone 0.15 (0.08, a brass instrument 0.53 against 0.55). It knows no oboe; two models of how alike two sounds are put it at 0.95 of its recording. The brass section is four players made of the trumpet and, under B flat 3, the trombone: a trumpet 0.91 (0.90).

- **Velocity** picks the layer (one to three, from soft to hard) and sets the level as its square. The Flute, the Pipe Organ and the Harpsichord have one. The Kalimba, measured at one strength, opens a low-pass with it too (Filter Velocity 35 %), as a softer thumb sounds duller.
- **Some recorded notes are left out,** as they stood out from the notes around them: ten of the electric guitar's hard ones, which swell by 2 to 4 dB after the pick where their neighbours hold; the acoustic guitar's E5, damped at once where it is picked softly, so that it came 6.6 dB louder from velocity 69 to 70; and the harp's hard C5, which dies away so fast that a harder key played almost 6 dB softer. A test holds every key of every instrument within 5 dB of the key beside it, and from one layer to the next.
- **The Vibraphone's motor** is its LFO: 5 Hz on the level, 15 % deep.
- **A key let go** damps the note as the instrument does: a guitar's and the electric bass's in 0.12 to 0.13 s, a piano's in 0.25 s, a vibraphone's and a harpsichord's in 0.5 s. A harp's, a marimba's and the other mallets' ring on for 1 to 2 s; a flute's and an oboe's stop in 0.15 s, the other winds', the brass's and the strings' in 0.3 s, the organ's in 0.45 s, as the room they were recorded in lets them go.
- **Piano or Grand Piano?** Piano is there at once. Grand Piano is a download of 73 MB, with four layers, the sustain pedal's resonance and every note's own colour.

## Grand Piano

Grand Piano (Sampler, Keys) is the one preset whose sound doesn't come with Phazite: it plays Grand Piano.sfz from the Phazite Grand Piano pack, a concert grand recorded at four velocities (226 recordings, 428 regions), in the public domain, which Phazite downloads only when the user asks (`docs/design/devices/sampler.md`). The preset names its instrument by the pack's form (`pack:Phazite Grand Piano/Grand Piano.sfz`), which every computer reads from its own packs' folder, and its Velocity is 0: the instrument answers velocity itself, as its source does, by its layers (which recording plays) and by its full velocity tracking (`amp_veltrack=100`: the level as the velocity squared, since every layer's recordings are about as loud as the others'), and the Sampler's Velocity would square it again. Measured with the pack, the level climbs evenly from velocity 1 to 127 (on middle C about -90, -26, -18, -10.5 and -6 dBFS at velocities 1, 40, 64, 100 and 127: the velocity squared, with no step of a decibel where a layer gives way to the next; the `piano-pack` suite prints the whole curve for three keys). Picked where the pack isn't installed, the window offers the pack first, and puts the preset where it was picked once the pack is in.

Its level follows the rule below, the peak first: at -3.25 dB its four-note chord peaks at -3.0 dBFS, and middle C at velocity 100 reads -19.2 LUFS, under the keys' aim of -16, as the electric pianos' notes are. One note peaks at -10.5 dBFS; the keys at velocity 40, 76, 92 and 120 (one in each layer) peak from -30.0 to -24.7, -17.5 to -15.1, -15.8 to -11.6 and -10.2 to -7.0 dBFS. `tests/FactoryPresetTests.cpp` leaves it out of its renders, which play without the pack; the `piano-pack` suite of `tests/PianoPackTests.cpp` measures it with the pack, and checks the pack's files and its zip against the pin. ctest skips it; run it with the pack's folder and its zip:

```
$env:PHAZITE_PIANO_PACK = "<the pack's folder, Phazite Grand Piano>"
$env:PHAZITE_PIANO_PACK_ZIP = "<Phazite-Grand-Piano-1.zip>"
build\windows-debug\phazite_tests_artefacts\Debug\phazite_tests.exe --test-suite=piano-pack --no-skip
```

## Leveling

A preset's level is set so that switching presets doesn't jump in loudness, and so that nothing clips, as the libraries users praise do and as users ask of the ones they don't (Diva's and SynthMaster's presets were re-leveled after complaints):
- **The loudness of one note at velocity 100,** its loudest momentary reading (EBU R128, 400 ms), aims at about -16 LUFS for the sustained kinds (basses, keys, brass, winds), -15 for leads, -17 for pads, strings and chords, and -19 to -20 for mallets, percussion and effects, whose short notes a 400 ms reading hears quieter than the ear does. Plucks sit lower, -22 to -25, where the chord's peak below holds their bright attacks. A new instrument plays at about -14 to -16.
- **Nothing peaks above -1 dBFS:** one note, and for a preset that plays chords (polyphonic, and not a bass, a drum or an effect) the four-note chord the preset tests play. Presets were leveled to -3 dBFS, for room, and the peak comes first: a preset whose chord reaches -3 dBFS stays there, though its note be quieter than its kind's aim (the supersaws, brass and electric pianos, whose chords peak high).
- **A kit's pads are balanced as a kit:** the kick its loudest, at about -16 LUFS in every kit so that switching kits doesn't jump, the snare and clap 3 to 5 LU under it, toms and percussion 5 to 8, hats and cymbals 8 to 11. The Percussion Kit has no kick: its drums sit where a kit's snare does.
- **The example songs keep their mix:** where a preset they use was re-leveled, the song's track is turned the other way.
- **At 48 kHz:** presets are leveled, and their tests play them, at 48 kHz. What plays differently at other rates is kept as it is there, and moves at the others: the synths' noise (`src/devices/dsp/Noise.h`) is the random numbers themselves at 48 kHz, as it was when Noise Riser, Noise Downlifter and the other presets with noise were leveled, and is as loud for each hertz at every other rate (0.37 dB down at 44.1 kHz, where the same noise spreads over a narrower band).

`tests/FactoryPresetTests.cpp` checks the peaks, and that each preset's loudness is within 12 LU of its instrument's median (13 for Chord Stab: [What is left](#what-is-left)).

## Checking them

`tests/PresetReport.cpp` measures every instrument preset and writes WAV files to listen to. ctest skips it; run it from a `windows-profile` build:

```
$env:PHAZITE_PRESET_REPORT = "<a folder>"
build\windows-profile\phazite_tests_artefacts\RelWithDebInfo\phazite_tests.exe --test-suite=preset-report --no-skip
```

`PHAZITE_PRESET_FILTER` limits it to presets whose path holds a text ("Synth/Bass"). The folder gets `report.md`: for each preset, its peak, loudness, attack, decay, release, brightness (spectral centroid) at 30 ms, 250 ms and 1 s, pitch against the note played, stereo width, what velocity does to its level and brightness, and its chord's peak; for each kit's pads, their peak, loudness, length, brightness and pitch (and a WAV of each, in a folder named after the kit); and for each sidechain preset, how far and how long it turns a steady sound down under each kit's kick on every beat at 120 BPM; and for each saturator preset, its harmonic distortion on a sine at three levels, and for each with its Band on (the exciter presets among them), how far it lifts each octave from 2 to 16 kHz of pink noise at three levels; for each EQ preset, its response at the centres of the third-octave bands; and for each Age preset, how far it swings a sine's pitch, what its band does to pink noise, how far it narrows the sides, its distortion of a sine at 1 and 8 kHz, its hiss's level and its crackles. Beside it, a WAV of each preset's note and of a phrase of its kind (a bass line, a melody, chords, an arpeggio, a beat), and of a pad pumping under each kit's kick. The 2026-11-08 pass used it to find what was wrong before it was fixed: the Square Lead fading out and in each 1.3 s (two squares 5 cents apart at equal levels), the Comb Pluck 15 dB quieter than the rest, the 808 kit's snare ringing three times as long as an 808's and its clap's noise centred near 5 kHz where an 808's peaks at 1 kHz, its kick sweeping as a 909's does, and its hats full of noise an 808 hasn't, no Synth preset brighter for a harder note, and three FM basses an octave below the note played.

## What is left

- **What the genres need and no synth stands for:** a muted trumpet, and kits for dembow, salsa, samba, amapiano and Rio funk, to be measured from recordings as the instruments and the kits here are.
- **Track presets that come with Phazite** (an instrument with its effects and macros, as Live's racks and Logic's patches are), for the sounds whose effects are part of them: the Juno pads with their chorus, the string machine with its ensemble.
- **An arpeggiator,** for the arps and sequences other libraries have.
- **More ways of playing the strings:** plucked (pizzicato), short (spiccato) and trembling (tremolo). Plucked by a whole section, they don't come out as one string's partials do: heard as nothing it knew, at 0.84 of the recording (2026-12-25).
- **A drum synth** with knobs for each voice (an 808's Decay and Tone, a 909's Tune and Attack), planned after v1 ([design section 15](design.md#15-sound-generator)): the kits here are each voice at one setting.
- **Two presets a test holds:** `tests/SynthTests.cpp` checks Hypersaw Lead's and Chord Stab's renders bit for bit, so neither's sound changed, though Chord Stab sits 4.4 LU under the plucks' quietest aim (-29.4 LUFS, its chord at -5.1 dBFS): raising it takes that test's hash with it.
- **Listening:** every number above was measured, not heard; the owner's ears are the last check.
