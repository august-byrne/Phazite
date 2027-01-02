# Privacy, licences and trademarks

*Design section 22.*

Phazite is free software under the AGPL-3.0-or-later. It works with no account and no network, ships only code and
fonts under compatible licences, and names other companies' products only in plain text. This page also covers how
Phazite is installed and updated.

## Status

| Feature | State | Note |
| --- | --- | --- |
| No account | Built | The activity bar has no Account icon until an account does something ([window.md](window.md)) |
| Usage numbers, only once the user agreed | Built | Asked once Phazite has its server's address; everyone can see the totals |
| Crash reports, each sent only if the user says so | Built | Asked once Phazite has its server's address; until then the log gets each, and the last one is kept to ask about |
| No personal data in project files | Built | |
| Online only for what the user asked for or agreed to | Built | The sound packs and the plug-ins to download, the update check, the AI Assistant with a provider's model, and a song shared by a link, whose listeners' notes Phazite looks for by itself; usage numbers and a crash's report after a yes |
| Update check as Phazite opens | Built | Off until the user turns it on |
| AI Assistant | Built | Off until the user chooses a provider; sends to that provider alone, over HTTPS whenever a key goes with it to another computer |
| API keys in the system's store for passwords | Built | Windows' Credential Manager; on Linux a file only the user can read |
| AI Control | Built | An MCP server on 127.0.0.1 alone, off until the user turns it on |
| Downloads checked against a SHA-256 | Built | |
| Models that hear, downloaded when asked and run on this computer | Built | [ai.md](ai.md#models-that-hear) |
| Third-party notices next to the app, in the installer and in the About box | Built | |
| About Phazite | Built | |
| Windows installer and uninstaller, with file associations | Built | Not yet tried by a person on a clean PC |
| Updating from inside Phazite | Built | Not yet tried by a person: no release is published yet (roadmap step 4.5) |
| Code signing, and checking an update's publisher | Planned | Roadmap step 4.3 |
| ASIO® and VST® logos | Declined | They are not under a free licence |

## Privacy

- **No account.** Projects and their history stay on the user's computer. How Phazite is used is sent only once the user
  agreed ([below](#usage-numbers)), and a crash report only when they click **Send** ([below](#crash-reports)).
- **No personal data in project files.** A project file is the song alone, without the user's name, and the files
  it plays are kept by their paths within the project's folder.
- **A project's history names no one.** It knows each computer that writes it by an ID made at random, once, and
  kept in the app's settings, never by the computer's name or the user's ([versions.md](versions.md)).
- **Downloads:** Phazite downloads only what the user asks it to: a sound pack, its own or another maker's, or a plug-in
  ([catalogue.md](catalogue.md)), each from the release on GitHub that Phazite is built to install, over HTTPS,
  following redirects only to HTTPS. Phazite checks each download against the size and SHA-256 it was built with.
- **Models that hear** ([ai.md](ai.md#models-that-hear)): each downloads the same way, from a window that shows its licence
  first. Convert to MIDI and Detect Chords open that window where their model isn't there yet; Basic Pitch's licence is
  accepted first. The audio stays on the computer, where Phazite's own code runs the model.
- **Updates:** Phazite asks whether a newer version is out only when the user asks (Help > Check for Updates...), or
  each time it opens once the user has turned on **Check for Updates When Phazite Opens**, which is off until then.
  A check reads one small file from Phazite's latest GitHub release and sends nothing but the request.
- **The AI Assistant** (Settings > AI Assistant) talks to the model the user chooses, and to nobody until they choose
  one.
  - *A model on this computer:* Phazite sends nothing off it. With Ollama nothing else does either, but for the models
    it lists that run on its makers' servers, which Phazite marks as not on this computer. LM Studio, or a server of the
    user's own here, may itself use a model on another computer: Phazite can't tell, and the settings say so.
  - *A provider's model* (Claude, OpenAI, Google Gemini, or a server whose address the user gives): the messages the
    user writes and what the model reads of the song to answer them, its names, notes, chords and settings, go to that
    provider and nowhere else. Never sound, files or the user's name. The settings say so beside the choice, in words,
    and the panel's model button under the pointer. Requests to OpenAI ask it to store nothing (`store: false`); what a
    provider keeps is otherwise by its own terms.
  - *How:* over HTTPS alone but to this computer, or, without a key, to a server on the user's own network. A redirect
    is never followed, so a server can't pass the key or the song on to another.
  - *The key* is kept in Windows' Credential Manager, encrypted for the user's account on this computer and not carried
    to others by a roaming profile; on Linux in a file of its own that only the user's account can read. It is in no
    setting, project, log or error's text, isn't shown again once saved, and is sent to its own provider alone. A key
    given for a server of the user's own is dropped when its address changes.
  - *The conversation* is kept in memory alone, and forgotten with the project closed.
- **A song shared by a link** ([sharing.md](sharing.md)) goes to Phazite's own sharing server, only when the user
  chooses **Share link** in the Export window and then Share: its sound, its title, its version's name, its bars, its
  sections and how loud each bar is; and its stems with their names and colours, where the user ticked **Include
  Stems** there. Never the project, nor the user's name. Whoever has the link can listen, until it ends 30 days after
  its last mix or the user takes it down. A key made at random, kept in a file only the user's account can read, says
  whose a song is. Which links a song has is kept in a folder only the user's account can open; its project has an ID
  made at random and no link. Once a first song was shared, choosing Share link and opening Shared Songs ask the
  server for the list of them, with that key and nothing else. A listener's note that the user ticks off or deletes is
  ticked off or deleted there too, with the key, as only whose link it is may do that; and a reply goes there with
  what the user wrote and the name they typed, if any. By itself Phazite does two things: while a project is open
  whose song was shared, it stays connected to the server, without the key, to get what listeners write on its links
  as they write it (**View > Listener Notes** ends that); and it sends again what couldn't be sent when the user did
  it: a reply, a note ticked off or deleted, and a mix to take down that they stopped, or were told didn't get there.
  What listeners wrote is kept in that same folder, never in a project.
- **AI Control** (Settings > AI Control) lets an AI app the user chooses read and change their songs through the Model
  Context Protocol. It is the one time Phazite listens on a port, and only while it is turned on, which it is not until
  the user does it. It listens on the computer's own address, 127.0.0.1, which no other computer can reach, and closes
  any connection from elsewhere. It takes a request only with the token from a file of its own in the app's data folder
  (`ai-control-token.txt`, readable by its user alone), and none from a web page: a request whose Host or Origin names
  anything but 127.0.0.1 at its port is refused, `localhost` too, since a client given `localhost` may try the IPv6
  address `::1` first, where Phazite doesn't listen and another program could, and take the token. A refused request
  closes its connection, so that refused requests can't hold the few connections the server serves at once. Another
  program may hold the port while Phazite is off and catch the token a client keeps sending: each new port makes a new
  token, a port in use says to choose another and copy the setup again, and Phazite never listens with a token it
  couldn't store. It sends nothing anywhere itself. What the AI app does with what it
  reads is that app's affair, as a plug-in's is: an app that uses a cloud model sends it to its provider.
- **Plug-ins** are other people's programs. What a plug-in sends or stores is its own affair
  ([plugin-hosting.md](plugin-hosting.md)).
- **Settings** are a file in the user's application data. They hold no key or password: the assistant's keys and AI
  Control's token are kept apart from them, as above.

### Usage numbers

Where people spend their time in Phazite, and whether it crashes, is worth knowing and can't be known without asking them.
So Phazite asks whether it may send that, and counts nothing before the answer is yes.

- **What goes,** once a day that is over: the day, Phazite's version, the system ("Windows 11"), whether Phazite crashed, the
  whole minutes each part of the window was used, and how often each command ran. No name, no ID, not the key of the songs
  shared, and nothing of a song, a file or a plug-in: a part is one of thirteen names, and a command's ID comes with Phazite.
  A command that runs over and over while its key is held down counts once. A day on which Phazite was updated goes with the
  version it began with.
- **How a minute counts:** a sign of use is a command that runs, or the pointer, moved or pressed over something of
  Phazite's while Phazite is in front, for which it looks once a second. The time between two such signs goes to the part used
  last, unless a minute or more went by, and the part under the pointer is the one from then on; a menu or a divider keeps
  the one before. So a song that plays while no one touches Phazite counts for no part, and typing a name or turning the
  wheel with the pointer still counts only with what is done before and after. What the AI Assistant runs, or an app that
  the user let in with AI Control, counts as the user's own commands do.
- **Asked once:** on a page of the welcome window ([getting-started.md](getting-started.md)); and who closed that window
  before the page, or had Phazite before there was one, sees one notice as Phazite opens, which leads there. Not again after
  that. **Send Usage Numbers**, in Settings > Privacy and the command palette, switches it at any time.
- **Open to see:** **Show Usage Numbers Sent...** shows the text that went last, word for word, or, before the first, today's
  so far. The server's page shows everyone's totals to anyone, and the welcome window links to it.
- **On this computer:** a day's counts are in a file in `Usage Numbers`, in Phazite's own folder on this computer, which only
  the user's account can open. They are deleted once they were sent, after a week, and as the user switches the numbers off
  (what another program held then, as Phazite closes or starts with them off); and where they are of a day later than
  tomorrow, as a clock that was wrong left them. So a computer whose clock is far behind as Phazite opens loses the days that
  weren't sent yet. The text sent last stays for the user to read. Where the server can't be reached, Phazite tries again an
  hour later.
- **Once each:** a day's text is written down before it goes, so that none goes that the user couldn't read; only where they
  switch the numbers off just as a day goes, its text isn't kept, though the server may have it. The text says which day went
  last, and none up to that goes any more, also where its file couldn't be deleted or the clock was put back. Only where the
  server took a day and its answer got lost, the day goes again, and counts as one more person's: without an ID, nobody can
  tell.
- **At the server,** a day's numbers are added to that day's totals and not kept by themselves. Everyone sees the totals of
  30 days together and how many people sent something on each of 90 days, both added up anew once a day at most, and only
  after a day on which at least ten networks sent something. What only one of them did, such as a command that nobody else
  used, shows there too, but not whose it was. What has come since, and a single day's totals, which with few users are
  nearly what each of them sent, only whoever runs the server can see, with a password. It takes ten a day from one network,
  which it knows by a short name made of its address and a random number: thousands of addresses share it, and it is another
  one tomorrow. Cloudflare, on whose computers it runs, sees each request with the address it came from, and can show
  samples of the last 31 days' to whoever runs the server: on a day on which one copy of Phazite alone sent something, those
  can tell where it came from.

### Crash reports

A crash that nobody hears of stays. So Phazite writes down where it stopped, and asks the next time it opens whether
that may go to its server.

- **What it says:** Phazite's version and which build it is, the system, the day, how long Phazite had been open, what
  happened ("access violation reading 0x18"), whether on the message thread, and where: the calls that led there, each
  as a program's or a library's file and a number ("Phazite.exe+0x1234"). No name, no ID, no folder, and nothing of a
  song. The file of a driver can be among them, or of another program that works inside Phazite: an overlay, a screen
  reader, what adds itself to Windows' own window for opening files. A plug-in's can't, as plug-ins run in helpers, whose
  crashes write no report.
- **Text, not a dump:** a page that anyone can read before it goes. A dump holds the program's memory, and with it the
  song.
- **Asked each time:** the window shows the whole of it, with **Send** and **Don't Send**, two buttons of the same look
  and neither chosen beforehand. It comes once the project is open, nothing else asks, Phazite is in front and no text is
  being typed, so that no key meant for something else answers it: Escape never does, and Return only once Tab has led to a
  button. To close it is not to send it, and Phazite's window can't be closed before, as with every dialog. Where the
  system ends Phazite first, which the question doesn't hold up, it comes again at the next start, or about the next crash
  if there was one by then: there is one question at a time.
- **An answer holds at once:** Send moves the report into a file of its own before anything goes out, and Don't Send
  deletes it, so that a crash right after neither loses a yes nor asks again after a no.
- **How it is written:** a program that crashed can trust neither its memory nor its locks, so everything the report
  needs is made ready as Phazite starts, its file open among it (`src/app/CrashWriter.h`), and a damaged stack is told as far
  as it can be read. On Windows each thread, unless its stack is small, keeps 32 KB of it for the report that it is used up.
  Then Phazite ends as it would have without it, with Windows' own dump where the PC keeps those.
- **On this computer:** in `Crash Reports`, in Phazite's own folder on this computer. It goes from there once it was
  sent, or as the user says no. Where the server can't be reached, it waits for the next start. Phazite's log has the
  text of every crash, sent or not.
- **At the server:** only whoever runs it can read them, with a password, grouped by the first place in Phazite's own
  code. A report goes after 180 days. The server takes ten a day from one network, which it knows as for the usage
  numbers.
- **Reading one:** a released Phazite has no symbols, so its places are numbers. The list of its functions, which is
  made with the installer and the Linux archive, gives them their names (`tools/read-crash.pl`;
  [../releasing.md](../releasing.md#reading-a-crash-report)).

## Licences

- **Phazite is AGPL-3.0-or-later.** Every C and C++ file starts with its SPDX line.
- **Compatibility:** only code under licences compatible with it is added: GPL-3.0, AGPL-3.0, LGPL-2.1-or-later,
  LGPL-3.0, MIT, BSD-2-Clause, BSD-3-Clause, Apache-2.0, ISC, Zlib, BSL-1.0 (the Boost Software License, a lax
  licence the FSF lists as compatible with the GPL; the owner, 2026-11-21, for the immer library) and MPL-2.0 (the
  Mozilla Public License; the owner, 2026-12-24, for Eigen, the matrices behind the Amp's captures). The 4-clause BSD
  licence is not.
- **MPL-2.0's copyleft is by the file.** Its files stay under it, changed or not, and may be part of a work under the
  AGPL, as its section 3.3 says; not those marked "Incompatible With Secondary Licenses", of which Eigen has none. Its
  text goes with every copy, and whoever gets one is told where the source is (section 3.2): `NOTICES.txt` does.
- **No proprietary code:** nothing under a proprietary licence alone is compiled in, and no dependency's proprietary
  option is turned on. The ASIO SDK headers bundled with JUCE are used under Steinberg's GPLv3 option, and the
  VST 3 SDK under the MIT licence.
- **What Phazite is built with** is listed in [../third-party.md](../third-party.md), with each part's licence and
  role.
- **Fonts** may also use the SIL Open Font License 1.1. They ship as separate files next to the app, not compiled
  into it, with their licence text and copyright notice. The UI font is Inter.
- **Sounds:** the program holds no sounds or samples. Phazite's sound packs are CC0 1.0 and separate downloads from
  their own repository, and the other makers' packs it lists are CC0 1.0 too. The metronome's click and the startup
  sound are synthesized; the instruments and drums that come with it are synthesized or made of measurements.
- **Example songs** that someone else made ship as their notes alone, under CC0 or CC BY only, credited in the
  song's description, its project's notes and the notices.
- **The formats' specifications:** [../project-format.md](../project-format.md) and
  [../versions-format.md](../versions-format.md) are under the AGPL, as all of Phazite is, and each says that
  implementing its format, in software of any licence, open or closed, needs no permission: copyright covers the
  text, not the format.

### Notices

- **One list:** `resources/licenses/notices.json` names everything from others that ships, compiled into the app
  and its helper or a font next to it, JUCE's bundled libraries included, each with its version, licence, copyright
  and use.
- **Next to the app:** as it configures, CMake copies each one's text into `licenses/` next to the app, with
  Phazite's own licence and the GPL, version 3, that the ASIO SDK is used under, and writes `NOTICES.txt` from the
  list.
- **In the installer:** the installer shows `NOTICES.txt` on its first page, and installs them all.
- **A test** checks that every notice has its text, and that nothing else is in the folder.

### About Phazite

Help > About Phazite shows:

- the logo and the version; **Copy Version** copies it with the system's name, for a report;
- "Copyright (C) 2026 the Phazite contributors";
- the notice the AGPL asks every interactive program under it to show: that it comes with no warranty, that it may
  be shared and changed under the licence, and where the licence is;
- **Source Code**, a link to the source;
- every licence in a list, Phazite's first, with the text of the one chosen beside it;
- the trademarks' sentences under them.

## Trademarks

- VST is a registered trademark of Steinberg Media Technologies GmbH.
- ASIO is a registered trademark of Steinberg Media Technologies GmbH.
- Visual Studio Code is a trademark of Microsoft Corporation. Phazite isn't affiliated with or endorsed by
  Microsoft, and its themes don't carry VS Code's name.
- Other product names in Phazite and its documentation are trademarks of their respective owners. They are used
  only to say what Phazite works with, to compare, or to say what a sound is like, and Phazite isn't affiliated with
  their owners.

**Naming ASIO and VST.** Phazite names both in plain text, as it must to say which driver or plug-in format to
choose. Documentation that names ASIO writes "ASIO®" at its first mention and carries the sentence above. The About
box, `NOTICES.txt` and the documentation carry both sentences.

**No ASIO or VST logos.** Phazite uses the ASIO SDK under the GPL, version 3, and the VST 3 SDK under the MIT
licence. Under those, using the names or the logos is optional, and if they are used, Steinberg's usage guidelines
apply. The logos are not under a free licence, so shipping them would break the rule that everything Phazite ships
is. If Steinberg asks for the logo where ASIO is configured, it can be added there.

**Presets after classic instruments** are named by their sound, never by a trademark
([../presets.md](../presets.md)):

- "808" and "909" are used: they have become the words for those sounds.
- The makers' model names and company names are never used, and neither are near-variants of a mark.
- Every other classic is named by its sound: Acid Bass, Tine E-Piano, String Machine.

## Installing and updating

### The installer

- The Windows installer is made with Inno Setup from `packaging/windows/Phazite.iss`, through CMake's `installer`
  target. It carries an uninstaller.
- **For the user who runs it, without administrator rights,** in `%LOCALAPPDATA%\Programs\Phazite`, so that an
  update needs no prompt for administrator rights. `/ALLUSERS` installs for every user.
- Its first page shows `NOTICES.txt`, with Next, not "I accept": the GPL family's licences don't ask to be accepted
  to use the program.
- **File associations:** a `.phazite` file opens in Phazite, with its icon. A `.dawproject` file gets Phazite in its
  Open With menu, which imports it, without taking the file type from the DAW the user has.
- One Phazite runs at a time. A file opened while Phazite runs goes to that Phazite, which asks to save the open
  project first.
- **The uninstaller** takes the app, its shortcuts and its associations away, and leaves the user's projects,
  presets, sound packs, settings and the models downloaded.

### Updates

- A release carries `phazite-update.json`: its version, its page, and the address, size and SHA-256 of the installer for
  Windows and of the archive for Linux. `tools/release.sh` writes it.
- On Linux, Phazite takes only the version and the page from it, and leads to that page, which has the archive.
- Phazite takes an installer only from its own GitHub releases, over HTTPS only, following redirects only to HTTPS,
  and never more bytes than the update file says.
- It checks the installer's SHA-256 once it has it, and again just before it runs it.
- It runs the installer only when the user clicks **Install and Restart**. The project is saved first if the user
  wants, Phazite closes, and the installer, which waits for Phazite to close, updates it silently and opens it
  again.
- **A newer release shows** as a badge on the settings' icon at the activity bar's foot, and in the update command's
  name ("Update to Phazite 0.2.0..."). It never opens a window by itself.

## Decisions

- No account: a DAW holds people's unreleased work, and nothing about it leaves the computer unasked.
- Usage numbers are asked for, with nothing chosen beforehand, go to Phazite's own server and to no company that analyses
  them, and everyone can see the totals (the owner, 2026-12-30).
- Each crash report is asked for, in a window that shows all of it (the owner, 2026-12-30). There is no switch that sends them
  all: what one says is the user's to read first.
- The update check is opt-in and sends nothing but the request.
- The AI Assistant sends from the user's computer to the provider they chose, with no server of Phazite's between,
  which would see the song and the key.
- Updates come only from Phazite's own releases, checked twice by SHA-256, because an updater runs a program.
- The installer is per user and needs no administrator rights, so that updates are silent.
- Copyright is "the Phazite contributors", with no personal name.
- No ASIO or VST logos: they are optional under the licences Phazite uses and are not free to ship.
- "808" and "909" name sounds; makers' marks are never used in preset names.
- Fonts and sounds stay outside the program: fonts as files beside it, sounds as a separate download.
- The formats' texts stay under the AGPL, and say that implementing the formats needs no permission.

## Not built

- Code signing of the app and the installer: Planned (roadmap step 4.3). Until then Windows' SmartScreen warns of
  the installer. Once Phazite is signed, it also checks that an update is signed by the same publisher.
- A published release with its downloads and update file: what makes one is built, a version's tag that CI turns into a
  draft release ([../releasing.md](../releasing.md), roadmap step 4.5). The first tag is the owner's to push.
- An update that installs itself on Linux. Until then a newer archive installs over the Phazite that is there
  ([../building.md](../building.md#the-linux-archive)).
- Crash reports: a line of the user's own on what they were doing.
- Three gaps in the crash reports. Some crashes leave none: on Windows, where the system ends Phazite without telling it, as it
  does once a compiler's guard finds a damaged stack; on Linux, a stack that ran out on another thread than the message thread.
  A crash at every start, before the window is up, is in the log alone, as nothing can ask. And a report whose answer from the
  server got lost goes twice.
- An account, and anything kept online but a song shared by a link: Planned, opt-in.
- A trademark lawyer's look at the preset names before a release: not done.

## In the code

- `resources/licenses/notices.json`, `cmake/PhaziteNotices.cmake`: the notices and what puts them next to the app.
- `src/ui/shell/AboutPanel.h`, `src/song/engine/AppInfo.h`: the About box, the version and the copyright.
- `src/services/Updates.h`, `src/ui/shell/UpdatePanel.h`, `tools/release.sh`: the update check, and what writes its file.
- `src/services/SoundPack.h`: a sound pack's download, and the pins of Phazite Sounds and Phazite Grand Piano
  (`SoundPack::getPinnedReleases()`); `src/services/Catalogue.h`: the list that pins the other packs and the plug-ins.
- `src/services/Download.h`: the one download they all use: HTTPS and its redirects, the size cap, the SHA-256 and a cancel.
- `src/services/Settings.h`: every setting, among them `updateCheck` and `computer`.
- `src/services/SecretStore.h`, `ChatExchange.h`: where the assistant's keys are kept, and the one place that sends
  them.
- `src/services/UsageNumbers.h`: what is counted of a day, kept and sent; `src/ui/shell/UsageWatch.h`: which part of the
  window is in use; `src/ui/shell/UsagePanels.h`: the question, and what was sent last.
- `src/app/CrashWriter.h`: what is written as Phazite crashes; `src/services/CrashReports.h`: what becomes of it;
  `src/ui/shell/CrashReportPanel.h`: the question; `cmake/MakePlacesList.cmake`, `tools/read-crash.pl`: the names of its places.
- `src/services/Sharing.h`, `SharingServer.h`: the key to the songs shared, and all that the sharing server is sent;
  `src/services/ListenerNotes.h`: when it is asked what listeners wrote.
- `packaging/windows/Phazite.iss`, `tools/test-installer.ps1`: the installer and its check.
- `tools/release.sh`, `packaging/release-page.md`: a version's release on GitHub and what its page says.
- `src/app/Main.cpp`: one Phazite at a time, and the `PhaziteRunning` mutex the installer waits for.
- Tests: `tests/AboutPanelTests.cpp`, `tests/UpdatesTests.cpp`, `tests/SoundPackTests.cpp`, `tests/DownloadTests.cpp`,
  `tests/ChatSetupTests.cpp` (the keys and the addresses they go to), `tests/UsageNumbersTests.cpp`,
  `tests/UsageWatchTests.cpp`, `tests/CrashReportsTests.cpp`, and `tests/CrashWriterTests.cpp`, which crashes a program of its
  own in every way there is.
- [../third-party.md](../third-party.md): the code from others, and its licences.
