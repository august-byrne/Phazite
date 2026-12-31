---
title: Versions
description: Save versions of a song, hear old ones against it, go back, try ideas on branches and recover lost work.
sidebar:
  order: 12
---

Phazite keeps the history of each song in its project folder. It needs no account and no network. Click the clock at the left of the window to open **Versions**.

## Save a version

Type a name in the field at the top and click **Save Version**. **Ctrl+Enter** in the field does the same. **Ctrl+Alt+S** saves one from anywhere (**Ctrl+N** with FL Studio's shortcuts).

- A version holds the whole song.
- The first line you type is its name. The lines after it are a note.
- If you type nothing, the version is named by what changed, such as "Update Bass and Drums".
- **Save Version** is greyed out while nothing has changed since the last version.

Right-click a version and choose **Rename Version...** to change its name later.

**Undo Last Version**, under **Version** in the **...** menu at the top, takes the last version off again. The song stays as it is and the name goes back into the field.

## See what changed

**Changes** lists what you changed since the last version, a line for each track. **A** means added, **M** changed and **D** deleted. The master has its own line. The song's tempo, sections and chords share one.

| Gesture | Does |
|---|---|
| Click a line | Selects its track in the song |
| Click the arrow on a line | Makes that track what it was in the last version |
| Click the arrow beside **Changes** | Makes the whole song what it was |

Undo brings the changes back.

## Go back

**History** lists every version. The newest is at the top.

| To | Do |
|---|---|
| See what a version changed | Click it. Click it again to fold it |
| Get one track back | Right-click the version and choose **Compare with the Song**. Then click the arrow on the track's line |
| Get the whole song back | Right-click the version and choose **Restore This Version** |

**Compare with the Song** lists everything that differs between the version and the song. **Done** closes the list.

Going back removes no version. Undo takes it back.

## Hear an old version against the song

Double-click a version in **History** to open it. The song becomes that version and goes on playing at the same beat. **Back to Now** brings back your song with its unsaved changes and its undo steps. **Escape** in the view does the same.

**A/B** in the transport bar (**N**) switches between the song and the last version. Once you've opened another version, it switches to that one.

When someone writes about a mix you shared, their note opens the version they heard ([Share link](exporting.md#your-listeners-notes-in-the-song)).

Saving or exporting goes back to your song first.

If you change an open version or record into it, Phazite starts a branch there. The version and your song both stay as they were. Click **Back to main** in the notice to return to your song.

### Bounces

A bounce is a version kept as an audio file. With one, you can hear a version whose plug-ins you no longer have.

- **Bounce** in a version's right-click menu makes one. **Bounce Each Version** in the menu beside **Save Version** makes one every time you save a version.
- The play mark on a version plays its bounce in place of the song. Phazite matches the loudness of the two.
- When you change something in the song, you hear the song again.

## Try an idea on a branch

A branch works like a copy of the song with a history of its own. Use one for a remix or a radio edit. The name of the branch you're on is at the top of the view.

| To | Do |
|---|---|
| Start a branch from the song as it is | Click the branch's name and choose **Create new branch...** |
| Start one from an old version | Right-click the version and choose **Create Branch** |
| Switch to another branch | Click the branch's name and choose the other one |
| Take one track from another branch | Right-click that branch's last version and choose **Compare with the Song**. Then click the arrow on the track's line |
| Take everything from another branch | Choose **Branch > Merge Branch...** in the **...** menu |
| Delete a branch | Choose **Branch > Delete Branch...** in the **...** menu |

Each branch keeps its own unsaved changes. The song goes on playing when you switch.

### Merging

1. **Merge Branch...** lists what the other branch changed. Click **Merge** to take all of it.
2. A line marked as a conflict was changed on both branches. Click it to choose **Keep This Branch's**, **Take the Other Branch's** or **Take What Was Before**. You hear each choice at once.
3. Save a version to finish. **Cancel** puts the song back as it was before the merge.

## Recover lost versions

**Recover Lost Versions...** in the **...** menu lists the versions you undid and the branches you deleted in the last 30 days. Click one to get it back as a branch. A deleted branch comes back with the changes you left on it.

After 30 days they leave the list. Their files stay in the project's `Versions` folder.

## Automatic saves: a history without asking

Phazite also saves the song by itself while it differs from the last version:

- when the project opens
- every 10 minutes
- before a restore, a merge or anything else that replaces the song

These saves are the grey rows in **History**. Several in a row fold into one. Click it to unfold them. The arrow on a save makes the song what it was then.

The list keeps every save of the last two hours, one an hour for a day and one a day for 30 days. **Show Automatic Saves** in the **...** menu hides them.

**Undo History** at the bottom of the view lists the changes you made since the project opened. Click one to go back or forward to it. The list starts again when you switch branches.

## Newer versions

The view tells you when the branch has versions that your song doesn't have yet. Another computer may have saved them. They're also there after you put back an older copy of the project file.

- **Take the Newer Versions** makes the song the newest version. You see it when you have no changes of your own.
- **Merge the Newer Versions** joins them with your changes. Save a version afterwards to keep both.

With an older copy of the project file, **Save Version** stays greyed out until you do one of these. Choose **Create new branch...** to go on from the older song instead.

## In a synced folder

You can keep a project in a synced folder, such as Dropbox or OneDrive, and work on it from two computers in turn. Each computer writes its own files into the `Versions` folder, so neither overwrites the other's.

- The other computer's versions show as [newer versions](#newer-versions) when you open the project.
- If both computers saved a version before the folder synced, the view names the other computer's. Right-click that version and choose **Merge into** your branch.
- If your song's branch hasn't arrived yet, the view says so and you can't save a version. Let the folder finish syncing and open the project again.

## If the history is damaged

- If the last version can't be read, the view says so. **Reset Branch to Last Readable Version** in the **...** menu goes back to one that can. The song stays as it is.
- **Verify History** in the **...** menu checks every version and the audio it plays. It names what is missing or damaged. Choose it again to stop it.

Versions use the audio files in the project's `Audio` folder and hold no copies of them. **Clean Up Unused Audio...** never offers a file that one of them needs.
