---
title: AI Control
description: Let an AI app you choose read and change your song, its changes on a branch of their own that you keep or throw away.
sidebar:
  order: 14
---

AI Control lets an AI app of your choice work on your song through the Model Context Protocol (MCP): a model on your own
computer in LM Studio, or any app that speaks MCP, such as Claude Code. The app runs Phazite's commands as tools: it
reads the song's tracks, devices, clips, notes, sections and chords, and changes them. Everything it changes goes on a
branch of its own, so your song stays as it was until you decide.

To talk to a model in Phazite's own window, with no other app, use the [AI Assistant](ai-assistant.md).

What the app does with what it reads is the app's affair: an app that uses a model in the cloud sends it to that model's
provider.

## Turn it on

AI Control is off until you turn it on: **Settings > AI Control**.

- **AI Control** switches it on and off.
- **Tools:** **Small** offers the app 37 tools, a list short enough for local models: reading the song, adding and
  changing tracks, devices, presets, clips, notes and sections, the tempo and the key, play and stop, making drum sounds
  in the Sound Generator, and undoing its own steps. **Full** has 57, for a large model: it adds solo, grouping and
  moving tracks, containers, splitting and trimming clips, fades and the other settings of an audio clip, moving and
  laying out sections, the loop, and checking the mix for likely problems. Changing it ends the apps' sessions, so that
  they ask again which tools there are.
- **Port:** 4830 unless another program uses it. A new port makes a new token.
- **Copy Setup** puts what the app needs on the clipboard: Phazite's address and a token. **New Token** makes another,
  and the apps you gave the old one can no longer connect.

The token opens your songs to whoever has it. Keep it out of files you share, such as a project's `.mcp.json` in a
repository.

## Connect an app

**LM Studio** (0.3.17 or newer): in the **Program** tab on the right, **Install > Edit mcp.json**, and paste what Copy
Setup copied. Load a model that can use tools; LM Studio asks before each tool call unless you allow it.

**Claude Code:** paste what Copy Setup copied into a `.mcp.json` file in the folder you start it in, or run
`claude mcp add --transport http phazite http://127.0.0.1:4830/mcp --header "Authorization: Bearer <token>"`.

**Other apps:** any MCP app that connects to a server over HTTP with a header of its own: give it the address
`http://127.0.0.1:4830/mcp` and the header `Authorization: Bearer <token>`. Use `127.0.0.1`, not `localhost`: Phazite
answers only at that address. An app that only starts programs on your computer can reach Phazite through a bridge
such as `mcp-remote`.

## Where its changes go

The project must be saved, since its changes go on a branch of its versions.

Reading the song, playing it and making drum sounds change nothing in it, so they make no branch. When the app makes its
first change, Phazite saves a version of the song as it is (if it has changes since its last version), then makes a
branch named for the app and the time, such as **LM Studio 14:32**, and goes on there. Your branch keeps the song as you
left it, with what you change while that version is saved. The transport bar says **LM Studio is editing**, with
**Stop**. While you are merging branches, the app's first change is refused until you save the merge or cancel it.

Each change the app makes is one undo step, named for what it did, which **Undo** takes back as it takes back yours;
muting and solo, as always, are none. The app can undo its own latest steps, never yours. Only one app edits at a time.
While you drag something, its changes wait until you let go (up to 30 seconds).

When the app has asked for nothing for 5 minutes, or ends its session, a version of its changes is saved on its branch,
with which app made it. Its next change goes on there if you are still on that branch, and starts a new one from where
you are if not. If you switch to another branch in the middle of its work, its changes are refused until you come back:
it never writes to another branch, and never moves you.

**Stop** saves that version at once, and no AI app changes or plays the song, or makes sounds, from then on, not even one
that connects again. They can still read it. **Continue**, in Stop's place, lets them go on.

## Keep it or throw it away

Then the versions do the rest ([Versions](versions.md)): see what the app changed, track by track; hear its version
against yours with **A/B**; open any of its versions live. To keep its work, switch to your branch and **Merge
Branch...** its branch; to throw it away, switch to your branch and **Delete Branch...** its own. A version the app made
says so under the pointer in the history: **Made by LM Studio 0.3.31**.

## Safety

- Phazite listens only while AI Control is on, only on your computer's own address (127.0.0.1), which no other computer
  can reach, and only to a request that carries the token.
- No web page can reach it: a request from a browser's page is refused.
- Turning AI Control off ends every app's session at once.
