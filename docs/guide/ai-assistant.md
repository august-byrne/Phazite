---
title: AI Assistant
description: Ask a model of your choice, on your computer or from a provider with your own API key, for changes to your song or about it.
sidebar:
  order: 13
---

The AI Assistant is a conversation about your song in the left panel: the speech bubble down the left of the window, or
**View > AI Assistant**. Ask for something ("Add a bass that follows the chords", "Make the drums quieter in the verse",
"Which key is this in?") and the model does it with Phazite's own commands, or answers. Everything it changes goes on a
branch of its own, so your song stays as it was until you decide.

Phazite has no model of its own. You choose whose answers, and until you do the assistant is off and nothing is sent
anywhere.

## Choose a model

**Choose a Model...** in the panel, or **Settings > AI Assistant**:

**On your computer,** free and private, with a program that runs models there:

1. Install [Ollama](https://ollama.com) or [LM Studio](https://lmstudio.ai), and download a model there that can use
   tools; each says which can. In LM Studio, turn its server on too (**Developer** tab).
2. Set **Provider** to **Ollama** or **LM Studio**, and pick the model under **Model**.

A larger model follows what you ask better and needs more memory. If one loses the thread, ask for one thing at a time.

**From a provider,** with your own API key:

1. Set **Provider** to **Claude**, **OpenAI** or **Google Gemini**.
2. **Get a Key** opens the provider's page, where you make a key. Paste it under **API Key** and press **Save**. The
   provider bills your account there for what the assistant uses; a subscription to its chat app usually doesn't cover it.
3. Pick the model under **Model**. Phazite has already picked one the provider is known for.

On Linux, Phazite can't reach a provider yet: it is built there without what a secure connection needs. A model on your
computer works.

**Another server** takes the address of any server that speaks OpenAI's chat completions, and a key if it asks for one.
If the list under **Model** doesn't have your model, type its name there.

**What Leaves This Computer,** under the model, says where your song goes with the choice you made.

## Ask

Type in the field at the foot of the panel and press **Enter**; **Shift+Enter** starts a new line. The answer shows as it
is written, with a line for each command the model runs. **Stop** ends it. When an answer didn't come, the panel says why,
with **Try Again**.

The model knows your song only by reading it: its tracks, devices, clips, notes, sections and chords, and what you have
selected, so "make this clip darker" works. It can't hear the song.

**New Conversation**, at the top of the panel, makes the model forget what was said; what it changed stays. Phazite keeps
the conversation only while the project is open.

## Where its changes go

The project must be saved, since the changes go on a branch of its versions.

When the assistant makes its first change, Phazite saves a version of the song as it is (if it has changes since its last
version), then makes a branch named for the model and the time, and goes on there. The transport bar says it is editing.
As each answer ends, its changes are saved as a version, and your next message goes on from there. Each change is also one
undo step.

Then keep it or throw it away ([Versions](versions.md)): hear it against yours with **A/B**, see what changed track by
track, and switch to your branch to **Merge Branch...** the assistant's or **Delete Branch...** it. If you switch to
another branch between answers, the next change starts a new branch from there.

## Your key and your song

- Phazite keeps the key in Windows' Credential Manager (on Linux, in a file only your account can read), and sends it to
  its provider alone. It isn't shown again; **Remove** deletes it.
- With a provider's model, what you write and what the model reads of your song (names, notes, chords and settings, never
  sound) go from your computer straight to that provider, whose own terms apply to it.
- With a model on your computer, Phazite sends nothing off it. Ollama also lists models that run on its own servers;
  Phazite marks those **not on this computer**. LM Studio, or another program on your computer, may use a model on
  another one, which Phazite can't tell.

To use an AI app you already have instead, see [AI Control](ai-control.md).
