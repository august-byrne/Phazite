# Sharing a song by a link

*Design section 18.*

A producer sends a mix to someone and wants to know what they think, and where. Phazite sends the finished song to its
sharing server and gets a link. Whoever has the link hears the song in a browser, on a phone too, and leaves notes at
exact times, which everyone with the link sees. A link lasts 30 days, and one person can share 25 songs at a time.

Phazite makes the song's sound, sends it and lists what is shared. The page that plays it and the server are the
website's (its repository, `phazite-site`: `src/listen/` and `server/`, whose README says how the server is asked, what
it keeps and what it costs).

## Status

| Feature | State | Note |
| --- | --- | --- |
| Share link, in Export Song | Built | Shown once Phazite has its server's address, as the server isn't online yet |
| Shared Songs: how many, their notes, when each ends, and a way to stop sharing one | Built | Shown as the share link is |
| The page that plays a song, with its bars, its sections and the listeners' notes | Built | In the website's repository |
| 25 songs at a time for one person, for 30 days | Built | The server's rule; until people can sign in, a person is one copy of Phazite |
| The listeners' notes in the song, at their bars, on their version | Planned | No roadmap step yet |
| The whole project on the same link, for someone who works on the song too | Planned | No roadmap step yet |
| A passcode on a link | Planned | On the server first |
| A sending that goes on where it stopped | Planned | On the server first; now a song whose connection breaks is sent again whole |
| Signing in, with the list of shared songs on the website | Planned | No roadmap step yet |

## Sharing one

**Export Song** offers **Share link** beside the song and its stems. There is no file to choose a place for, no format
and no loudness: a title and a version's name, and **Share**.

- **The title** is the project's name. **The version** is the name given to the version the song is now, or "Mix" where it
  has none or something changed since. Both can be typed over, and one left empty is what it was.
- **Its sound** is the song through the master, from its start until its tails are over, as an export has it, at the
  level it plays at. It is a file in a folder of Phazite's that only the user's account can open, gone as soon as it was
  sent or not. One that a crash left there goes a day later, when the next song is shared.
- **It runs in the background,** as every export does: its bar is half the sound's making and half its sending. Cancel,
  Escape (which asks first) and closing the window stop it, and what had reached the server is taken down again: at once,
  or before the list is asked for next where the server can't be reached then. As Phazite closes it waits up to three
  seconds for that. A link whose sound never came goes by itself after an hour. A song that is there before the question
  is answered waits for the answer: its link is copied only then, or it is taken down.
- **The link is copied** once the song is there, and stays in the window with Copy Link and Open Page. The same title and
  version can't be shared twice in a row, so that a second click makes no second link.
- What was chosen is not kept: the next Export window opens with the file last exported, not with a share link.

A link takes a song of up to 45 minutes and 10,000 bars. Phazite says so before it makes the sound.

### What is sent

- **The song's sound,** which is all of it that can be heard.
- **What the page draws:** the title, the version's name, the day, where each bar starts, the sections with their names and
  colours, and how loud each bar is, in 32 slices.
- **A key,** which says whose the song is ([below](#the-key)).

Never the project, its tracks, clips, notes or devices, nor the user's name.

Nothing is asked of the server before the user shares a first song. After that Phazite asks it for the list, with the key
and nothing else, when **Share link** is chosen in the Export window and when Shared Songs opens; an export to a file asks
nothing.

### The sound: Opus, in an MP4 file

A link's song is heard to be judged, so what the format does to it must not show; and it is sent from homes and heard on
phones, so it should be small. **Opus at 256 kbit/s** does both: a song of 3:30 takes 6.6 MB, where a 24-bit WAV takes 56,
and every browser of today plays it.

- **By measuring,** with the model of the ear that chose the MP3's encoder
  ([MP3](projects-saving-export.md#mp3)): some of the coding's noise may be heard in 0.5 % of a full mix's moments at 256,
  1.3 % at 192 and 0.2 % at 320.
- **By listening:** in [a blind test](https://hydrogenaudio.org/index.php/topic,120007.0.html) a trained listener couldn't
  tell any of 12 hard samples from the original at about 192. The one weak spot found is a noise of a special shape, which
  [two listeners](https://hydrogenaudio.org/index.php/topic,122093.0.html) could tell at 256; 35 sounds like it, tried with
  Phazite's encoder, showed nothing.

What is Phazite's own about it:

- It is in an **MP4 file** with its index in front, not in Opus' own Ogg file: Safari
  [gets an Ogg file's length wrong](https://bugs.webkit.org/show_bug.cgi?id=293310), and with it every place in the song.
- **Its first sound is where the song's is,** and it is exactly as long: what the coder puts before the sound is skipped as
  the format says, and checked with the server's own reader.
- libopus, which JUCE brings for reading, writes it. The file around it is Phazite's own
  (`src/player/project/internal/OpusWriter.h`), as no library in Phazite writes one.

## The songs shared

**File > Shared Songs...** lists the songs on the server, the newest first: each with its title, its version, the day it
was shared, how many notes listeners left and in how many days it ends (the tooltip has the hour). Above them stands how
many of the 25 they are. **Copy Link** and **Open Page** act on the chosen song. **Stop Sharing...** asks first, and says
how many notes go with it; then the link stops working at once. A song that ended is no longer there. One whose sound
didn't arrive, as the connection broke, says so and has no link to copy.

The Export window says how many are shared too, and shows the list in its own place; **Back** or Escape returns to the song
as it was about to be shared. With 25 shared, it says why there can be no more until one is stopped or ends.

The list is the server's answer each time, never a copy kept here: a song shared from this Phazite and taken down for a
report is gone from it as well. While the server can't be reached, the window says so, with **Try Again**.

## The key

There is no account. The server knows whose a song is by a key: 32 random bytes that Phazite makes with the first song
shared. It is kept in `Sharing key.txt` in Phazite's folder of settings, which only the user's account can read, and is
sent to the sharing server alone, over HTTPS. Phazite follows no redirect, and sends a sound, which the key goes with, where
the server says only if that is one of its own addresses. The server keeps only the key's SHA-256.

- **One person is one key,** and so one copy of Phazite: on two computers, 25 songs each, and each lists its own.
- **Without the key nobody can take its songs down.** They end after their 30 days. So a key file that can't be read is
  reported and never replaced.
- Signing in, once there is an account, will hold the keys of its owner's copies of Phazite: what was shared before comes
  along, and the website can show the same list.

## Where the server is

`phazitesServer` in `src/services/Sharing.cpp` holds the server's address. It is empty until the server is online, and as
long as it is, nothing in Phazite speaks of sharing: no choice in the Export window, no command, nothing in the menu. With
the address go the sentences that say so in the table above and in the guide ([Exporting](../guide/exporting.md#share-link)).
The environment variable `PHAZITE_SHARE_SERVER` names another server as Phazite starts, to try one on this computer
(`http://localhost:8787`).

## Decisions

- **Sharing is an export,** not a button of its own: it renders the song and ends in one place, as the others do (the
  owner, 2026-12-28).
- **No copy stays on the user's computer:** the file only exists to be sent (the owner, 2026-12-28).
- **Opus at 256 kbit/s,** weighed against 320, 192 and MP3 (the owner, 2026-12-28): nothing should come between a listener
  and the mix, and what 192 saves is pennies.
- **25 songs at a time, 30 days each,** in the free mode (the owner, 2026-12-29). The server says how many there can be, so
  another number needs no new Phazite.
- **The end is the server's to say.** Before a song is shared the window says 30 days; after that, the day the server gave.
- **What changes nothing asks nothing:** copying a link or opening its page is one click; only taking a song down asks.
- **One window at a time:** the Export window shows the list inside itself, rather than a window over a window over the song.

## Not built

What the status table lists as planned ([the backlog](../backlog.md#app-and-services) has the rows). Before testers get
links, the server also needs a nightly copy of the notes, and the terms and contacts that a service has to give.

## In the code

- `src/player/project/Export.h` (`ExportSettings::Format::opus`), `internal/OpusWriter.h`: the sound and its file.
- `src/player/project/SharedSong.h`, `internal/SharedSong.h`: what a link says of a song, and what it takes.
- `src/services/SharingServer.h`: what the server is asked, and its answers read as anyone's are; `src/services/Sharing.h`:
  the key, a song being sent and the list, as the windows use them.
- `src/ui/shell/ExportPanel.h`, `ShareForm.h`: the Export window with its share link; `SharedSongsPanel.h`: the list.
- `src/app/MainWindow.cpp`: the names a link starts with, the command and the notice.
- Tests: `tests/OpusWriterTests.cpp`, `tests/SharedSongTests.cpp`, `tests/SharingTests.cpp`,
  `tests/SharingWindowsTests.cpp`, `tests/MainWindowTests.cpp`; the server's answers in `tests/FuzzTests.cpp`.
