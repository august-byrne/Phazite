# Sound generator

*Design section 15.*

The sound generator makes new kicks, snares and other drum sounds a set at a time, for the user to try in the song and
keep or favourite the ones they like. Its first version is built; what comes after version 1 is marked below.

## Status

| Feature | State | Note |
| --- | --- | --- |
| The generator's window: a set of sounds by drum type and character | Built | **Add > Sound Generator** |
| A text box for the drum and its character | Built | A table of words, no model |
| Keep, favourite, lock, more like this, history | Built | |
| Sounds fitted to the project's key and tempo | Built | |
| A recipe kept with every sound | Built | In the sound's own file |
| `sound.generate`, the same as a command for an AI | Built | [ai.md](ai.md) |
| Loudness that matches the kit | Planned | After v1; every sound peaks at -6 dB for now, as the factory drums do |
| A drum synthesizer as an instrument | Planned | After v1 |
| Breeding two favourites; generation that complements the kit in use | Planned | After v1 |
| A trained (neural) model as the engine | Planned | After v1; no model with a licence that fits Phazite's exists |

## The window

- **Open it** from **Add > Sound Generator**, the right-click menu of a track that plays a drum sampler, or the command
  search. It stays open beside the main window, as the Genre Guide does, because its sounds are dragged into the song. Every
  shortcut works in it. Its close button hides it; Escape stops what plays or is tried first, and hides it the next time.
- **Ask in words** ("punchy dark kick"), or pick a drum from the list and switch character words on: punchy, boomy,
  tight, dirty, dark, bright, short, long, lo-fi. The words before the list, where they name a drum. The window says
  which words it didn't use, so that nobody thinks "glassy" did something.
- **Generate** makes a set: 5 sounds, or as many as the field says, from 1 to 24.
- **For each sound:** a click plays it, a drag puts it on a track or a pad, and:
  - **Keep** saves it in the project's `Generated` folder, which is no change to the song, and lists it first in the
    browser's Recent.
  - **Star** saves it in `Documents/Phazite/Generated Sounds` with the browser's star.
  - **Lock** keeps it in its place while Generate makes the others again.
  - **More Like This** makes a set around it, as far from it as the slider says.
- **Try on (track)** plays each sound clicked on the selected track's drum sampler, in the beat: Swap
  ([browser.md](browser.md)) puts it on the pad for its drum. Keep then leaves it there as one undo step, and so
  does any other change to the song, with the sound's own copy in the project's `Audio` folder from that moment on, as the
  file tried goes again. Switching Try off, closing the window or the project, and Save As bring the old sound back.
- **Hold** keeps a trait (its pitch, its length, how bright it is...) of the sound clicked last in every sound made next.
- **Fit the song's key and tempo**, on at first, tunes kicks, 808s and toms to the key's root or fifth, whichever is
  nearer, and shortens a sound that would still ring as the next beat comes (an 808: the next bar), unless it was
  asked to be long.
- **Back and Next** go through the last 100 sets, for as long as Phazite runs.

## The engine: drum synthesis and evolution

- **A recipe** is a kind of drum, eight traits as whole numbers from 0 to 1000 (pitch, pitch drop, length, attack, noise,
  brightness, drive, grit), a seed for its noise, and the engine's version. The synthesis of the factory kits
  (`DrumSynthesis.h`) makes the sound from it at any sample rate. Whole numbers, so that a recipe is the same on every
  compiler and through every file.
- **Generate** draws each trait from the range its character words give; two words about one trait meet in the middle.
  Each sound is measured, and one too faint, too short, or too dull or bright for its kind is drawn again, three times
  at most.
- **A sound is made once,** for that measure and for the outline its card draws, on the message thread: 5 sounds show
  within 30 ms, 24 within 0.14 s (2027-01-01).
- **The same seed gives the same set.** The draws come from the seed, the sound's place and the try alone, by a
  generator of Phazite's own, as the standard library's distributions differ from one compiler to the next. A locked
  sound therefore changes none of the others.
- **More like this** moves each trait by at most the distance, and keeps the sound's own seed, so that its noise stays.

## Decisions

- **Sets of sounds to choose from,** not one sound made to order: the user keeps what they like each time.
- **Synthesis and evolution first, not a trained model.** No drum-generation model with a licence that fits the AGPL
  exists, synthesized drums are a staple of electronic music anyway, and a recipe is small, repeatable and editable.
  A trained model would add most for realistic acoustic drums, later, behind the same interface.
- **Every sound keeps its recipe,** so results can be reproduced and labelled accurately ([ai.md](ai.md)).
- **The recipe is in the sound's own WAV file,** as JSON in its comment, not in a file beside it or in the project: it
  can't be parted from the sound by a copy, a rename or a move to another project.
- **One function makes every set,** for the window and for `sound.generate`, so that an AI's sounds are the ones the user
  sees, and nothing an AI can ask for is out of the user's reach.
- **`sound.generate` changes nothing in the song,** so an AI's call of it starts no branch: the user keeps what they like
  by hand. It isn't one that only reads, as each call shows another set in the window: after the user's Stop, while the
  song records or renders and with no project open it is refused, as play is ([ai.md](ai.md)).
- **Before v1** (the owner, 2026-12-25): its first version; the drum synthesizer, breeding and a trained model after it.

## Not built

- Opening it from a drum pad or the browser, and steering away from the frequencies the drums in use fill.
- What the table above plans for after version 1.

## In the code

- `src/devices/drums/DrumRecipe.h`: the recipe, its sound and its measures.
- `src/model/generator/`: the words, the sets, the files with their recipes, and the pad a sound is tried on.
- `src/services/SoundGenerator.h`: the sets of this run, locks, holds, keeping and starring, and `sound.generate`.
- `src/ui/shell/SoundGeneratorPanel.h`: what the window shows; `src/app/SideWindow.h`: the window.
- Tests: `tests/SoundGeneratorTests.cpp`, `SoundGeneratorPanelTests.cpp`, `MainWindowTests.cpp` (the window) and a case in
  `FuzzTests.cpp` (a file's recipe).
