---
title: Privacy
description: What Phazite and its website send, and when.
sidebar:
  order: 18
---

## Phazite

- **No account and no telemetry.** Phazite sends nothing about you or what you do with it.
- **It goes online only for these things:**
  - **Sound packs** (Phazite Sounds, Phazite Grand Piano, and those **Get More Sound Packs...** lists) download from GitHub over HTTPS when you ask for them, each checked against the SHA-256 Phazite was built with.
  - **Plug-ins** from **Get More Plug-ins and Sound Packs...** download from their makers' releases on GitHub over HTTPS only when you click **Install** or **Update**, each checked against the size and SHA-256 in the list that comes with Phazite; opening the page asks nothing of the network.
  - **Updates:** **Help > Check for Updates...** reads one small file from Phazite's latest release on GitHub, and sends nothing but the request. **Check for Updates When Phazite Opens**, off until you turn it on, does the same each time Phazite opens. An installer downloads only when you click **Download and Install**: over HTTPS, from Phazite's own releases, and checked by its size and SHA-256 before it runs.
  - **The AI Assistant** ([AI Assistant](ai-assistant.md)) is off until you choose whose model answers. With a provider's, on your own API key, it sends what you write to it, and what the model reads of your song to answer (names, notes, chords and settings, never sound), to that provider over HTTPS and to nobody else. With a model on your computer Phazite sends nothing off it; Ollama's models that run elsewhere are marked **not on this computer**, but LM Studio or another program may use a model on another computer without Phazite knowing. A server on your own network that asks for no key may be reached without HTTPS. Phazite keeps your key in Windows' Credential Manager (on Linux, in a file only your account can read), never in its settings or your projects.
  - **A song you share by a link** ([Exporting](exporting.md#share-link)) goes to Phazite's sharing server over HTTPS when you click **Share**: its sound, its title, its version's name, its bars and its sections, and nothing else of the project. Anyone who has the link can listen and leave notes, until it ends 30 days after its last mix or you stop sharing it. Then the server deletes the song and its notes. Once you've shared a song, choosing **Share link** or opening **Shared Songs...** asks the server which songs you share. Marking a listener's note as done, or deleting it, tells the server too. By itself Phazite only asks for the notes your listeners left about the song you have open, until you turn off **View > Listener Notes**, and tries again what didn't get through when you did it: a note marked or deleted, or a mix you canceled, which it has taken down. The server knows your songs by a key Phazite made at random, never by your name. Which links a song has and what your listeners wrote stays on your computer, in the folder `Shared Songs` in Phazite's folder (on Windows `%LOCALAPPDATA%\Phazite`, on Linux `~/.config/Phazite`), until you delete it there: the project holds only an ID made at random, so whoever gets the project gets neither. Cloudflare, whose computers it runs on, sees the requests to it.
  - GitHub sees the requests to it as it sees any visit to it, under [its privacy statement](https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement).
- **It listens on your computer only when you turn on AI Control** ([AI Control](ai-control.md)), off until you do: then an AI app you choose reaches it at your computer's own address, 127.0.0.1, which no other computer and no web page can reach, with a token only that app has. Phazite sends nothing to it unasked; an app that uses a model in the cloud sends what it reads to that model's provider.
- **Your projects hold no personal data.** A project file is the song alone, without your name; it keeps the files it plays by their paths within the project's folder, and its versions know each computer by an ID made at random, never by its name or yours.
- **Nor do your presets.** A preset keeps the sound files it plays in a folder beside it, named after it, and names them by their paths from there, so it never holds a path of your computer's (where your user name usually is). A plug-in installed for you alone is named by its file's name. What a plug-in keeps of its own settings in a preset is the plug-in's to say.

## This website

- Its pages are static files on GitHub Pages: no cookies, no analytics, no ads, and nothing loaded from other sites. Its fonts come from the site itself.
- If you pick a theme (Dark, Light or Auto), your browser keeps your pick for the next visit. Nothing else is kept.
- Search runs in your browser: what you type stays there.
- GitHub, which hosts it, logs visits for its own security, under the same privacy statement.
