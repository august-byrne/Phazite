# Sharing a song by a link

*Design section 18.*

A producer sends a mix to someone and wants to know what they think, and where. Phazite sends the finished song to its
sharing server and gets a link. Whoever has the link hears the song in a browser, on a phone too, and leaves notes at
exact times, which everyone with the link sees. The notes show in the song too, moments after they were written, at the
bars they are about, and are answered and ticked off there. The song's next mix can go to the same link, whose listeners
then switch between the two. Its stems can go along, for listeners to switch on and off. A link lasts 30 days from its
newest mix, and one person can share 25 songs at a time.

Phazite makes the song's sound, sends it and lists what is shared. The page that plays it and the server are the
website's (its repository, `phazite-site`: `src/listen/` and `server/`, whose README says how the server is asked, what
it keeps and what it costs).

## Status

| Feature | State | Note |
| --- | --- | --- |
| Share link, in Export Song | Built | Shown once Phazite has its server's address, as the server isn't online yet |
| The next mix on the same link, which holds five | Built | Shown as the share link is |
| The song's stems with it, each to be switched off or heard alone on the page | Built | Shown as the share link is; in Safari from version 26 |
| Shared Songs: how many, their notes, when each ends, and a way to stop sharing one | Built | Shown as the share link is |
| The page that plays a song, with its bars, its sections and the listeners' notes | Built | In the website's repository |
| 25 songs at a time for one person, for 30 days | Built | The server's rule; until people can sign in, a person is one copy of Phazite |
| The listeners' notes in the song, at their bars, to go to and to tick off | Built | Shown as the share link is |
| The version of the song that a note was left on, opened from the note | Built | Shown as the share link is |
| A note about one stem, which leads to its track | Built | Shown as the share link is |
| Replies to a note, written in the song and on the page | Built | Shown as the share link is |
| Notes and replies that show moments after they were written, in the song and on the page | Built | Shown as the share link is |
| The whole project on the same link, for someone who works on the song too | Planned | No roadmap step yet |
| A passcode on a link | Planned | On the server first |
| A sending that goes on where it stopped | Planned | On the server first; now a song whose connection breaks is sent again whole |
| Signing in, with the list of shared songs on the website | Planned | No roadmap step yet |

## Sharing one

**Export Song** offers **Share link** beside the song and its stems. There is no file to choose a place for, no format
and no loudness: where to send it, a title and a version's name, and **Share**.

- **Send to** offers a new link and those that are there ([the next mix](#the-next-mix-on-the-same-link)).
- **The title** is the project's name. **The version** is the name given to the version the song is now, or "Mix" where it
  has none or something changed since. Both can be typed over, and one left empty is what it was.
- **Include Stems** sends the song's stems too ([below](#its-stems)). Nothing ticks it but the user, unless the link's
  listeners have some now.
- **Its sound** is the song through the master, from its start until its tails are over, as an export has it, at the
  level it plays at. It is a file in a folder of Phazite's that only the user's account can open, gone as soon as it was
  sent or not. One that a crash left there goes once it is a day old, as Phazite starts or as the next song is shared.
- **It runs in the background,** as every export does: its bar is half the sound's making and half its sending. Cancel,
  Escape (which asks first) and closing the window stop it, and what had reached the server is taken down again
  ([below](#what-was-stopped)). A song that is there before the question is answered waits for the answer: its link is
  copied only then, or it is taken down.
- **The link is copied** once the song is there, and stays in the window with Copy Link and Open Page. What is shared from
  the window after that goes to the same link, and not under the same title and version again, so that a second click sends
  nothing twice.
- What was chosen is not kept: the next Export window opens with the file last exported, not with a share link.

A link takes a song of up to 45 minutes and 10,000 bars, with 2 to 32 stems, five hours of them in all. Phazite says so
before it makes the sound. A song with many stems may meet another limit first: the 95 MB of their file, about two hours
of stems that sound. How large they come out is known only once they are made, so that one is said then.

### The next mix on the same link

A song changes after its listeners have heard it. They should find the new mix where they are, beside the one they wrote
their notes on.

- **Send to starts at the link the song's last mix went to,** or at a new one for a song that was never shared. The box
  lists every link there is, by the title and the version its listeners hear first, long names cut short, with the day
  where two read alike, and the time of day where they still do.
- **The names follow the link:** its title, and a version's name that no mix on it has, "Mix 2" after "Mix". The version
  starts as the name the user gave the version the song is now, or "Mix": never "First version", which Phazite gives the
  one that a project begins with.
- **The newest mix plays first** on the link's page, and listeners switch between the mixes there: the song goes on from
  the same bar. A note belongs to the mix it was left on, and shows on the others at its bar.
- **A link holds five mixes.** One more takes the place of the oldest once it has arrived, and the window names that one
  before. The notes left on it stay.
- **Each mix is there for 30 days, and the link as long as its newest.** So a new mix keeps the link going without keeping
  every older one, and takes none of the 25 places.
- **Canceled, it is the new mix alone that goes:** the link and what was on it stay as they were. Only the oldest of five
  may have made room for it by then, as Phazite says when it asks whether to stop.

Which links a song has is known on this computer alone, in a folder that only the user's account can open. A project's
folder is passed on, and whoever has a link can listen, so **the project holds no link**: it has an ID made at random
(`Renders/Shared song.id`), by which its links are found again once the folder was moved or renamed. Opened from another
place it gets a new one, moved or copied (as Save As copies it), so what a copy is shared on after that is nothing of the
other's. A new project's first save takes them along. On another computer, or for someone else who gets the project, the
song has no link yet.

### Which version a mix is

A listener writes about the song as they heard it, and by the time their note is read the song has gone on. So Phazite
knows for each mix which [version](versions.md) of the song it is, taken as **Share** is clicked, the plug-ins' own
settings included.

- **A song that is one of its versions, with no changes since, is shared as that one.** For any other, Phazite saves a
  version, named as the mix is, with the note "Saved when Share was clicked." What the user typed for the next version of
  their own stays where it was typed, whatever comes of the mix's. Only Undo Last Version puts the mix's name and that
  note there, as it does any version's.
- **The sound is made of the song in the same moment,** so what is changed while it is made and sent is in neither. A song
  that plays stops first, as for any export, which puts the automation that it was writing into both.
- **Sharing never waits for it, nor fails for it.** While another version is being saved, or the project's versions are
  still being read, the mix's is found after that, unless the song has changed meanwhile. A mix whose version isn't known
  is shared as any other, and only nothing leads back to it.
- **None is saved where the user has something to decide first:** while a merge waits for its version, or while the branch
  has versions that the song doesn't follow yet, or a last one that can't be read
  ([the song tied to its version](versions.md#the-song-tied-to-its-version)). The Export window says that the project keeps
  the version only where it would.
- **Share saves no project.** With Auto Save off, a song shared and then closed with Don't Save opens as its file has it. The
  mix's version is there still, to be opened from a note, and the Versions view offers it as the newer version of the branch
  that it is.
- **This computer keeps which it is,** beside the song's links and as long as those, of the last 200 mixes. The server
  isn't told: it knows a version by the name that listeners see.

### What was stopped

A mix that its user stopped, or was told didn't get there, is one that nobody is to hear, though all of it may have
reached the server: the answer that said so can be lost. Phazite takes it down at once. Where the server can't be reached
then, the mix is kept in a file beside the links that the songs have, and asked to be taken down every ten minutes, before
the songs shared are listed, and as Phazite starts, until the server has done it or the mix's 30 days are over. As it
closes it waits up to three seconds for one that is being taken down. A mix whose sound never came goes from the server by
itself after an hour.

### What is sent

- **The song's sound,** which is all of it that can be heard.
- **What the page draws:** the title, the version's name, the day, where each bar starts, the sections with their names and
  colours, and how loud each bar is, in 32 slices.
- **With Include Stems ticked, the stems:** the sound of each, its name and its colour. Nothing of them otherwise.
- **A key,** which says whose the song is ([below](#the-key)).
- Later, **what the user writes under a listener's note** ([replies](#replies)), with the name they typed there, if any.

Never the project, its clips, notes or devices, nor the user's name, unless they type it.

Nothing is asked of the server before the user shares a first song. After that Phazite asks it for the list, with the
key and nothing else, when **Share link** is chosen in the Export window and when Shared Songs opens; an export to a
file asks nothing. By itself it does two things: it hears of what listeners write on the open song's links and asks for
it ([how](#how-phazite-gets-them)), without the key; and it has [what was stopped](#what-was-stopped) taken down.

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
  (`src/player/project/internal/OpusFile.h`), as no library in Phazite writes one.

### Its stems

A listener who finds the bass too loud wants to hear it alone, and a singer wants the song without the voice. With
**Include Stems** ticked, the stems go along that an export makes of the song, one for each track or bus that plays
something, and the link's page has a switch for each, and a way to hear it alone.

- **With all of them on, the page plays the song itself.** They load only once a listener opens their switches, and play
  only while one is off, all in time with one another to the sample. So having them changes nothing for who only
  listens.
- **They add up to the song,** so that nothing else changes as one is switched off. An export's stems don't: they are
  without what the master does, as they are to be mixed again, and House Groove's together are 1.5 dB louder than the
  song, and clip. So each of a link's gets its part of the master's sound ([how](#the-masters-sound-in-each-stem)).
- **They are in one file,** an MP4 file with a track of Opus for each, in turns of a second: one request gets a moment
  of all of them. Each has 160 kbit/s, or less where so many or so long ones would take more than 95 MB. House Groove's
  eight, two minutes long, take 11.3 MB beside the song's 4.2.
- **The newest mix alone has them.** The older one's go from the server as the next arrives. So where a link's listeners
  have stems, the box is ticked for its next mix, until the user says otherwise. A mix that went without them can't get
  them later: the song is shared once more, under another version's name.
- **All or none.** Listeners hear a mix once all of it is there, its stems too. Where they can't be made or sent, the
  song isn't shared, and Phazite says why, rather than leave them out.
- **Where a link can't have them,** the box is gray and says why: there are fewer than two, or more than 32, or too much
  of them. Tracks that are put into a bus are one stem.
- **Whoever has the link can save them,** as they can the song. The window says so beside the box.

A browser plays them if it lets a page decode sound piece by piece (WebCodecs): Chrome and Edge from version 94, Firefox
on a computer from 130, and Safari, on iPhones too, from 26. Any other plays the song, and says at the switches that it
can't play stems yet.

#### The master's sound in each stem

The master's devices play all of the song at once, so that no stem has a sound of its own behind them. Phazite works it
out (`src/player/project/internal/StemMastering.h`) from the song and the sum of its stems as they reach the master, in
pieces of 85 ms, one every 21 ms, at each frequency:

- **What the master made of the sum there,** louder or quieter and turned in its phase, as an equalizer, a compressor or
  a limiter does, every stem gets alike.
- **What the song has besides,** a saturation's overtones or a reverb, the stems share by how loud each is there and
  then.

So they add up to the song, whatever the master does, to 137 dB under it, and a stem that is silent stays silent. As
files of Opus House Groove's add up to it but for the coding's own noise, 23 dB under it, as loud and to the sample in
its place. Two cases fall short of that:

- **A master that is pushed hard** can leave a stem louder than full scale where the song isn't, which its file clips.
  With House Groove driven 6 dB into a limiter that is 34 dB under the song at the worst, less than the coding's noise.
- **Once all stems have been silent for three seconds,** what the master still plays, the end of a long reverb, is
  shared out among them alike.

How long a piece is weighs two faults. The shorter, the less it tells frequencies apart, and the more of the others gets
into a stem; the longer, the more of a note is heard before it begins. On House Groove half of these 85 ms put up to 7
dB more of the others into a stem's lows. Twice as long was better for some stems and worse for others, and let up to 4
dB more of a note be heard before its start, which is 38 dB under the note or less as it is.

Against a made-up master whose part in each stem is known, each stem came out with a fault 25 to 33 dB under it for an
equalizer, a compressor and a light saturation, and 14 to 16 dB under it for a hard one (its overtones 15 dB under the
song). Following the gain in shorter steps, or other floors under the division, changed that by a decibel or so.

## The songs shared

**File > Shared Songs...** lists the songs on the server, the newest first: each with its title, its version, the day it
was shared (of several mixes how many there are, and the newest's day), how many stems its listeners have, how many
notes they left and how many of them are done, and in how many days it ends (the tooltip has the hour). Above them
stands how many of the 25 they are. **Copy Link** and **Open Page** act on the chosen song. **Stop Sharing...** asks
first, and says how many notes go with it; then the link stops working at once, with every mix on it. What Phazite had
read of its notes stays [in the song](#what-listeners-wrote-in-the-song). A song that ended is no longer in the list.
One whose sound didn't arrive, as the connection broke, says so and has no link to copy.

The Export window says how many are shared too, and shows the list in its own place; **Back** or Escape returns to the song
as it was about to be shared. With 25 shared, it says why there can be no more until one is stopped or ends.

The list is the server's answer each time, never made from what is kept here: a song shared from this Phazite and taken
down for a report is gone from it as well. While the server can't be reached, the window says so, with **Try Again**.

## What listeners wrote, in the song

A note is about a bar, and whoever reads it has the song open. So what listeners write on a song's links shows in the
song, and is ticked off there. Phazite calls them **listener notes**, as a note is something else in a song.

- **Above the tracks,** a strip shows those that aren't dealt with, each at its bar with its first words. Notes too near
  one another for that share one mark, with their number, and each click on it goes on to its next note. A click on a
  mark goes there and opens its note under the strip, whole: who wrote it, about which bar and which mix, and when, with
  the replies to it. There it is answered with **Reply** ([below](#replies)), ticked off with **Done**, deleted with
  **Delete...** for everyone who has the link (Phazite asks first), or left for the one before it or the next. **Open
  Version** brings back the song that its writer heard ([below](#what-they-heard-opened-from-a-note)).
- **A dot marks what is new:** a note that the user hasn't opened, one whose writer has changed it, and one that someone
  else has replied to since. One that is done comes back to the strip for a reply, until it has been read.
- **In the Project view,** a list has all of them in the song's order, those dealt with too. A click on one goes there, and
  its box ticks it off.
- **In a notice** as they come ([how](#how-phazite-gets-them)).
- **As commands,** in **File > Listener Notes** and the command search: the way to the previous and the next, Reply,
  Done, the version it was left on, Delete..., all of them done, and a look for new ones. None has a key until the user
  gives it one.
- **View > Listener Notes** takes the strip away and brings it back.

What is less plain about them:

- **They are at a bar, not at a second,** as the tempo may have changed since the mix. A note stays at its bar's number
  where parts of the song were moved since: Phazite can't know what it was about.
- **They are nothing of the song's own:** no Undo, no version and no unsaved change has to do with them, and going to one
  while a take is being recorded opens it without moving the playhead, which would end the take.
- **They are other people's words.** They are drawn as plain text, each line without what shows nothing or turns the text
  around it. No command gives them back, as whatever runs Phazite's commands, an AI app or the assistant, could be told
  things by them.

### What they heard, opened from a note

"The bass is too loud here" is about a mix that the song has often left behind by the time the note is read. **Open
Version**, beside the open note, puts the song in its place as it was in that mix: the version that Phazite kept as it was
shared ([which version a mix is](#which-version-a-mix-is)), opened as from the Versions view
([a version open](versions.md#a-version-open)).

- **It opens at the note's bar,** counted in that version's own bars, and a song that plays goes on playing from there.
- **The button is Back to Now then.** It brings the song back as it is, at the beat where the playhead is, and **A/B
  Compare** goes from the one to the other and back: what they heard, and what became of it. The note stays open
  meanwhile, and the mix's other notes offer Back to Now too.
- **The song stays as it is,** as under any version that is open: an edit there starts a branch of its own.
- **Where it can't, the button is gray and says why:** the version isn't known, as the mix was shared from another
  computer, or none could be saved for it ([which version a mix is](#which-version-a-mix-is)); the project doesn't have it,
  as in a copy without its versions; the song is that one already; or something keeps every version from opening just then,
  such as a recording. One that turns out not to be readable, as a piece of it is damaged, is told of in a notice.

### A note about one stem

Whoever hears one stem alone on the page, and writes a note then, writes about that one. Its note says which, on the
page and in the song: "Bar 17 · Bass · Mia".

- **Opening it selects the track** that the stem was, which comes into view with its devices, beside the note's bar,
  and the clip editor shows its clip at that bar. Not while a take is being recorded, as a MIDI keyboard plays the
  selected track.
- **This computer keeps which track it was,** beside [the mix's version](#which-version-a-mix-is), for the last 50 mixes
  with stems, whatever the track is called since. Where it has gone from the song, or another computer shared the mix,
  it is the track whose stem would have that name now, if there is one.
- **In the version its writer heard** it is selected too, where the song as it is now may have it no more.

### Replies

"Which drum?" is asked where the note is, and answered there. Whoever has the link can write under a note on the page,
and the user in the song: the replies stand under the open note as they were written, one after the other, each with who
wrote it and when.

- **Reply** opens a form under the note, with the words and a name. Return sends it, Shift+Return starts a new line, and
  Escape closes the form. The name is empty until the user types one, as Phazite sends nothing of theirs that they
  didn't; the next reply begins with it.
- **The page marks the user's as the creator's,** which it knows by [the key](#the-key). In the song they say "You".
- **A reply's menu** copies its words, changes one of the user's own in its place, and deletes any, the listeners' too,
  for everyone who has the link. It asks first.
- **What was begun isn't lost.** A form that is closed, or left for another note, has its words again as it is opened,
  for as long as Phazite runs. A note that its writer deletes while the user writes under it stays in sight until they
  are through; then a notice offers their words, to be copied. Where the writer has it back meanwhile, the reply goes
  there.
- **A reply changes nothing about the tick:** what is dealt with stays so until the user says otherwise.
- **It shows at once,** with "Not sent yet" in the place of the time until the server has it. Where the server won't
  have it, as its link has no more room, it says "Couldn't be sent", and why in its tooltip and in a notice. Once a link
  has ended there are no more replies, and the button says so; one that still waited says so too, as soon as the server
  has said that the link is over.

### How Phazite gets them

- **It hears of them as they are written.** While a project is open that has links, Phazite stays connected to the
  server, which tells it moments after anything changes on one of them, and then asks for that link's notes. The server
  ends such a connection after ten minutes, and Phazite begins the next a moment later. While the server can't be
  reached, or something on the way there cuts each connection off, it tries again less and less often, every five
  minutes at last. The listeners' pages hear of the user's ticks and replies the same way.
- **Of a link that the server doesn't tell of** it asks by itself: as the project opens, as Phazite comes back to the
  front (once a minute at most) and every ten minutes while it is there. One that too many listen to at once is such a
  link, and so is each where something on the way to the server lets no connection stay open.
- **For any other project nobody is asked anything.** While **View > Listener Notes** is off, Phazite looks only when it
  is asked to, and at a link that still has to hear of a change made here.
- **What it asks** is each link's own notes, which whoever has the link can read, so the key doesn't go with it; and only for
  what is new, by the mark that the server gave the notes last.
- **One notice tells of what came:** how many notes and replies, the first three with where they are, who wrote them and
  their first words, and **Show**, which goes to the first. What comes to the note that is open in sight isn't told of:
  it shows there.
- **A tick shows at once** and goes to the server in the background, with the key, and there the note's writer sees it.
  So do a deletion and a reply. Where one can't be sent, it is kept, and tried again as soon as the server can be
  reached, and each minute while Phazite is in front. A note whose words its writer changes is open again, by the
  server's rule, and a note or a reply that they change while Phazite asks whether to delete it stays.
- **This computer keeps them, not the project,** as they are other people's names and words and a project's folder is passed
  on: beside the links, in `Shared Songs/Links` in Phazite's folder of local data (on Windows
  `%LOCALAPPDATA%\Phazite`, on Linux `~/.config/Phazite`), which only the user's account can open. So they show without
  the web too.
- **They stay once a link has ended** or was taken down: what is to be mended in the song still is. One that its writer
  deleted goes at the next look.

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

`phazitesServer` in `src/services/Sharing.cpp` holds the server's address. It is empty until the server is online, and
as long as it is, nothing in Phazite speaks of sharing: no choice in the Export window, no command, nothing in the menu;
nor of the usage numbers and the crash reports, which go to the same server
([privacy-licences.md](privacy-licences.md#usage-numbers)). With the address go the sentences that say so in the table
above and in the guide ([Exporting](../guide/exporting.md#share-link)). The environment variable `PHAZITE_SHARE_SERVER`
names another server as Phazite starts, to try one on this computer (`http://localhost:8787`).

## Decisions

- **Sharing is an export,** not a button of its own: it renders the song and ends in one place, as the others do (the
  owner, 2026-12-28).
- **No copy stays on the user's computer:** the file only exists to be sent (the owner, 2026-12-28).
- **Opus at 256 kbit/s,** weighed against 320, 192 and MP3 (the owner, 2026-12-28): nothing should come between a listener
  and the mix, and what 192 saves is pennies.
- **Stems go along where the user asks for them** (the owner, 2026-12-31: listeners switch them on and off, to hear them
  on their own or together), and never by themselves: whoever has the link can save them, and who only listens has no
  use for them.
- **They have the master's sound,** where an export's are without it: here they are heard as the song, there they are
  mixed again.
- **25 songs at a time, 30 days each,** in the free mode (the owner, 2026-12-29). The server says how many there can be, so
  another number needs no new Phazite.
- **A new mix joins the link** (the owner, 2026-12-30) rather than taking the place of the one there: listeners hear what
  changed, and a note stays beside what it was left on.
- **A song's links are kept on this computer, not in its project:** a project is posted, sent and backed up, and a link is
  all it takes to listen.
- **So are the notes on them,** and they outlive the link: they are the user's list of what to do (the owner asked for the
  notes in the song, 2026-12-30).
- **Notes are looked for unasked,** though nothing else is, as whoever shares a song waits for them; one switch ends it.
- **They are answered where the song is** (the owner, 2026-12-31), as they are ticked off there: whoever reads one has
  the song open, and what they want to know first is what was meant.
- **They show as they are written** (the owner, 2026-12-31), over a connection that stays open: it asks nothing of the
  server while nothing changes, where asking every few seconds would use up what the server may do in a day.
- **Replies are one list under their note,** the oldest first, without replies to a reply: a note is about one thing.
- **A note leads to the version its writer heard** (the owner, 2026-12-30), rather than to that mix's page or a bounce of
  it: there is the whole song to look into, and to take back what was better.
- **A version is never guessed by its name.** Two mixes can have the same, so where Phazite doesn't know which version one
  is, it says so.
- **The end is the server's to say.** Before a song is shared the window says 30 days; after that, the day the server gave.
- **What changes nothing asks nothing:** copying a link or opening its page is one click; only taking a song down asks.
- **One window at a time:** the Export window shows the list inside itself, rather than a window over a window over the song.

## Not built

What the status table lists as planned ([the backlog](../backlog.md#app-and-services) has the rows). Before testers get
links, the server also needs a nightly copy of the notes, and the terms and contacts that a service has to give.

## In the code

- `src/player/project/Export.h` (`ExportSettings::Format::opus`), `internal/OpusWriter.h`: the sound and its file;
  `internal/SharedStems.h`, `internal/StemMastering.h`: the stems in theirs, with the master's sound;
  `internal/OpusFile.h`: an MP4 file of one or several tracks of Opus.
- `src/player/project/SharedSong.h`, `internal/SharedSong.h`: what a link says of a song, and what it takes.
- `src/services/SharingServer.h`: what the server is asked, and its answers read as anyone's are;
  `src/services/Sharing.h`: the key, a song being sent and the list, as the windows use them;
  `src/services/SongLinks.h`: the links of the open project's song, and which tracks their mixes' stems were;
  `src/services/SharedVersions.h`: which version of it each mix is; `src/services/ListenerNotes.h`: what was written on
  them.
- `src/ui/shell/ExportPanel.h`, `ShareForm.h`: the Export window with its share link; `SharedSongsPanel.h`: the list.
- `src/ui/playlist/ListenerNotesLane.h`: the notes above the tracks, their commands and the way from one to its version;
  `ListenerConversation.h` beside it: the replies under the open one, and the form to write one;
  `src/ui/project/ListenerNotesPane.h`: their list; `src/ui/shell/ListenerNoteNotices.h`: the notices of new ones;
  `src/ui/components/ListenerNoteText.h`: how one reads on a line.
- `src/app/MainWindow.cpp`: the names a link starts with, the command and the notice.
- Tests: `tests/OpusWriterTests.cpp`, `tests/SharedStemsTests.cpp`, `tests/StemMasteringTests.cpp`,
  `tests/SharedSongTests.cpp`, `tests/SharingTests.cpp`, `tests/SongLinksTests.cpp`, `tests/SharedVersionsTests.cpp`,
  `tests/ListenerNotesTests.cpp`, `tests/ListenerNotesLaneTests.cpp`, `tests/ListenerConversationTests.cpp`,
  `tests/SharingWindowsTests.cpp`, `tests/MainWindowTests.cpp`; the server's answers in `tests/FuzzTests.cpp`, and the
  strip as the song plays in `tests/ScrollingFrameTests.cpp`.
