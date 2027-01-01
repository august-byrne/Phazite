# Releasing a version

A release starts with a tag. Push `v0.1.0`, and GitHub builds Phazite, tests it and puts the installer for Windows and the
archive for Linux on a draft page. Only you see the draft until you publish it. The tag itself is public at once.

## Before the tag

1. **The version** is the one in [CMakeLists.txt](../CMakeLists.txt), in `project(Phazite VERSION 0.1.0 ...)`. It is
   always three numbers.
2. **What is new** goes in [changelog.md](changelog.md), under a heading of its own above the entries it stands for:

   ```markdown
   ## Phazite 0.1.0 (2027-01-20)

   The first Phazite you can download.
   ```

   Write a few lines for musicians. They open the release's page. The rest of the page is
   [release-page.md](../packaging/release-page.md): how to install Phazite on each system, Windows' warning, and how to
   check a download. `sh tools/release.sh notes` shows your lines as the page will have them.
3. **Both reach `main`** like any change, after a full CI run. That run checks the release's files too.

For the first release, [README.md](../README.md) (Status), [building.md](building.md) and the guide's
[getting-started.md](guide/getting-started.md) also say that there are no downloads yet. Change those lines with the version.

## The tag

```powershell
git fetch origin
git tag v0.1.0 origin/main
git push origin v0.1.0
```

This tags what GitHub's `main` holds, whatever branch you are on.

CI takes about an hour and a half. Its **Checks** job fails in the first minutes if the tag isn't on `main`, if it isn't
the version in `CMakeLists.txt`, or if the changelog says nothing of that version. Cancel the run then, delete the tag
(below) and tag again.

Once every build and test has passed, the draft is on the
[releases page](https://github.com/august-byrne/Phazite/releases), and the run's page links to it. It has seven files:

| File | Who it is for |
|---|---|
| `Phazite-0.1.0-Setup.exe` | Everyone on Windows. It is the installer that CI installed, checked and uninstalled. |
| `Phazite-0.1.0-linux-x86_64.tar.xz` | Everyone on Linux. CI installed Phazite from it, checked it and uninstalled it. |
| `Phazite-0.1.0-Setup.exe.sha256`, `Phazite-0.1.0-linux-x86_64.tar.xz.sha256` | Anyone who checks a download. |
| `phazite-update.json` | Phazite's update check and the website's Download page. |
| `Phazite-0.1.0-places.gz`, `Phazite-0.1.0-linux-x86_64-places.gz` | You, to [read a crash report](#reading-a-crash-report) of this version, from Windows or from Linux. |

## Publishing it

Download the installer from the draft and try it first. Windows warns about it until Phazite is signed (roadmap 4.3). If you
have Linux at hand, try the archive too. Then press **Edit** on the draft, change its words if you like, and choose who
gets it:

- **Everyone:** press **Publish release**. Phazite's update check finds it at once, and the website within a day. To have
  it on the website in a few minutes, run the **Deploy** workflow of `phazite-site` by hand.
- **Testers first:** tick **Set as a pre-release**, then publish it. The update check and the website pass a pre-release
  over. It is public all the same: the releases page lists it, and GitHub tells the people who watch the repository's
  releases. Untick it later, and everyone gets it.

## When something is wrong

- **The `release` job failed:** press **Re-run failed jobs** on the run's page. It goes on with the draft it began, if
  there is one, and keeps the words you changed in it.
- **Before it is published:** delete the draft, then its tag (`git push --delete origin v0.1.0`, then
  `git tag --delete v0.1.0`). Fix what is wrong and tag again.
- **After it is published:** never change its files or move its tag. Phazite and the website know the downloads by their
  SHA-256s, and people have them already. Release the next version instead.

GitHub can hold you to the second rule: in the repository's **Settings**, under **Releases**, tick **Enable release
immutability**. It covers the releases published from then on.

## Reading a crash report

A report that somebody sent is on Phazite's server, at `/crashes`. It asks for your password, the server's `OWNER_KEY`.
One from an issue on GitHub is out of that person's `Phazite.log`.

It says where Phazite stopped in numbers: `Phazite.exe+0x1234`. Save its text as `report.txt`, download the list of that
version and system from its release, and run this in Git Bash, or on Linux:

```bash
perl tools/read-crash.pl Phazite-0.1.0-places.gz report.txt
```

It prints the report again with the name of a function beside each number. A list fits its own build alone: the script
says so if the report is of another. An installer or an archive that CI made of a branch has its list beside it, under
**Artifacts**.

Two things in a report mean more than they say:

- **An exception that nothing caught** can also be a call of `abort()` while an exception was being handled.
- **(in no file)** at the top is a call to where no code is, such as a function of an object that is gone. Further down it is a
  damaged part of the stack, and the places after it may be left over from earlier calls.

## Linux

The archive holds Phazite and a script that installs it ([building.md](building.md#the-linux-archive)). It needs a 64-bit
(x86-64) system as new as Ubuntu 24.04, where CI builds it and tries it at every push. It was also tried on Debian 13,
Ubuntu 26.04, Fedora 45 and Arch Linux (2027-01-01).

All of that was on a virtual screen: nobody has used Phazite on a Linux desktop yet (roadmap S8.3). These pages say so, so
change them once somebody has: [release-page.md](../packaging/release-page.md), the website's Download page, the guide's
[faq.md](guide/faq.md), [README.md](../README.md), [building.md](building.md) and [product.md](design/product.md).

## How it works

The `release` job of [ci.yml](../.github/workflows/ci.yml) runs [release.sh](../tools/release.sh) once every other job has
passed. The script checks the files against each other and the version, writes the update file and the page, and makes the
draft. It stops if the version has a release already, or a draft of another build's.
[test-release.sh](../tools/test-release.sh) tries all of that on made-up files at every push.

A run also keeps its installer (`windows-installer`) and its archive (`linux-archive`) for two weeks, under **Artifacts** on
the run's page, so you can try a branch without building it. Anyone signed in to GitHub can download them there. A pull
request's run keeps none.
