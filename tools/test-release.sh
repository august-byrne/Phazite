#!/bin/sh
# Tries tools/release.sh on a made-up repository, with made-up files and a stand-in for GitHub's command line, so that what
# runs for real only on a version's tag is seen to work on every push (CI's Checks job runs this). Nothing leaves this
# computer. The installer's SHA-256 and both lists of functions are written by the scripts that write the real ones
# (cmake/WriteSha256.cmake, cmake/MakePlacesList.cmake).
# Exits with 1 if anything wasn't as it should be, each on a line that starts with FAILED.
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
reached_the_end=no
trap 'rm -rf "$work"; [ "$reached_the_end" = yes ] || echo "FAILED  the test ended too soon, after the line above"' EXIT
unset GITHUB_ACTIONS GITHUB_STEP_SUMMARY || true
failures=0

report() { # what, whether it holds (0 as an exit code does)
    if [ "$2" -eq 0 ]; then
        echo "ok      $1"
    else
        echo "FAILED  $1"
        failures=$((failures + 1))
    fi
}

# What the script says of a command that must work, or must stop with words that hold a given text.
works() { # what, then the script's arguments
    what=$1
    shift
    rc=0
    said=$(sh "$work/tools/release.sh" "$@" 2>&1) || rc=$?
    report "$what" "$rc"
    [ "$rc" -eq 0 ] || printf '%s\n' "$said" | sed 's/^/        /'
}

stops() { # what, a text its reason holds, then the script's arguments
    what=$1 reason=$2
    shift 2
    rc=0
    said=$(sh "$work/tools/release.sh" "$@" 2>&1) || rc=$?

    case $rc:$said in
        1:*"$reason"*) report "$what" 0 ;;
        *)
            report "$what" 1
            printf '        ended with %s, saying: %s\n' "$rc" "$said" ;;
    esac
}

holds() { # what, a text, a fixed string that is in it
    case $2 in
        *"$3"*) report "$1" 0 ;;
        *) report "$1" 1 ;;
    esac
}

lacks() {
    case $2 in
        *"$3"*) report "$1" 1 ;;
        *) report "$1" 0 ;;
    esac
}

same() { # what, a text, what it should be
    if [ "$2" = "$3" ]; then report "$1" 0; else report "$1" 1; fi
}

given() { # what, an argument that gh was given, whole
    if grep -qxF -e "$2" "$ASKED" 2> /dev/null; then report "$1" 0; else report "$1" 1; fi
}

gone() { # what, a file that shouldn't be there
    if [ -e "$2" ]; then report "$1" 1; else report "$1" 0; fi
}

quietly() { # a command that has to work: what it says shows only if it doesn't
    "$@" > "$work/said" 2>&1 || { cat "$work/said"; return 1; }
}

# --- The made-up repository ---
mkdir -p "$work/tools" "$work/docs" "$work/packaging" "$work/bin"
cp "$here/tools/release.sh" "$work/tools/"
cp "$here/packaging/release-page.md" "$work/packaging/"
cat > "$work/CMakeLists.txt" <<'EOF'
project(Phazite VERSION 1.2.3 LANGUAGES C CXX)   # as Phazite's own
set(PHAZITE_SOURCE_URL "https://github.com/someone/Phazite")
EOF
cat > "$work/docs/changelog.md" <<'EOF'
# Changelog

## Phazite 1.2.30 (2030-01-01)

A later version's.

## Phazite 1.2.3 (2029-01-01)


The first line, with a \n that is no line's end, an & and 50 % more.

- A [doc](known-bugs.md#one), [the README](../README.md) and [another site](https://example.com/a).


## A step of it

Not in the notes.

## Phazite 1.2.2

An earlier version's.
EOF

# What the Windows job and the Linux job of CI make, in one folder, as the release job has it. The program for Linux is this
# computer's shell by Phazite's name: its list of functions needs a real one.
installer=Phazite-1.2.3-Setup.exe
archive=Phazite-1.2.3-linux-x86_64.tar.xz
windows_places=Phazite-1.2.3-places.gz
linux_places=Phazite-1.2.3-linux-x86_64-places.gz
files="$work/files"
make_files() {
    rm -rf "$files"
    mkdir -p "$files"
    printf 'an installer, as far as this test goes' > "$files/$installer"
    quietly cmake "-DINSTALLER=$files/$installer" -P "$here/cmake/WriteSha256.cmake"
    printf ' Phazite\n\n Timestamp is 6b34f151 (Mon Jan 01 12:00:00 2029)\n' > "$work/Phazite.map"
    quietly cmake "-DMAP=$work/Phazite.map" "-DLIST=$files/$windows_places" -P "$here/cmake/MakePlacesList.cmake"

    printf 'an archive, as far as this test goes' > "$files/$archive"
    (cd "$files" && sha256sum "$archive" > "$archive.sha256")
    cp "$(command -v sh)" "$work/Phazite"
    quietly cmake "-DPROGRAM=$work/Phazite" -DVERSION=1.2.3 "-DLIST=$files/$linux_places" -P "$here/cmake/MakePlacesList.cmake"
}

change() { # a file, what sed does to it
    sed "$2" "$files/$1" > "$work/changed"
    mv "$work/changed" "$files/$1"
}

sha256_of() {
    sha256sum "$files/$1" | cut -d ' ' -f 1
}

# --- The notes ---
works "it reads the version" version
same "the version is CMakeLists.txt's" "$said" 1.2.3

works "it finds the version's notes" notes
first='The first line, with a \n that is no line'"'"'s end, an & and 50 % more.'
same "they start at their first line, as it was written" "$(printf '%s\n' "$said" | sed -n 1p)" "$first"
same "they end with their last, before the next heading" "$(printf '%s\n' "$said" | wc -l | tr -d ' ')" 3
holds "a link to a doc leads to it at the tag" "$said" "[doc](https://github.com/someone/Phazite/blob/v1.2.3/docs/known-bugs.md#one)"
holds "a link out of docs leads to its file at the tag" "$said" "[the README](https://github.com/someone/Phazite/blob/v1.2.3/README.md)"
holds "a link to another site stays as it is" "$said" "[another site](https://example.com/a)"

# --- The files ---
make_files
works "files made as CI makes them pass" check "$files"
holds "it names Windows' installer" "$said" "$installer, 38 bytes, SHA-256 $(sha256_of "$installer")."
holds "and Linux' archive" "$said" "$archive, 36 bytes, SHA-256 $(sha256_of "$archive")."

change "$installer.sha256" 's/$/\r/'
works "so do they with Windows' line ends" check "$files"

mkdir "$work/windows" "$work/linux"
cp "$files/$installer" "$files/$installer.sha256" "$files/$windows_places" "$work/windows"
cp "$files/$archive" "$files/$archive.sha256" "$files/$linux_places" "$work/linux"
works "Windows' alone pass as Windows'" check "$work/windows" windows
works "Linux' alone pass as Linux'" check "$work/linux" linux
stops "Windows' alone are no release" "has no $archive: build the archive target of linux-release" check "$work/windows"
stops "nor are Linux' alone" "has no $installer: build the installer target of windows-release" check "$work/linux"
stops "it says which systems there are" '"macos" is neither windows nor linux' check "$files" macos

for file in "$installer.sha256" "$archive.sha256" "$windows_places" "$linux_places"; do
    make_files
    rm "$files/$file"
    stops "without $file it stops" "has no $file" check "$files"
done

for file in "$windows_places" "$linux_places"; do
    make_files
    printf 'x' > "$files/$file"
    stops "a $file that is no list stops it" "$file isn't the list" check "$files"
done

make_files
cp "$files/$windows_places" "$files/$linux_places"
stops "so does Windows' list for Linux'" "$linux_places isn't the list" check "$files"

make_files
quietly cmake "-DPROGRAM=$work/Phazite" -DVERSION=1.2.4 "-DLIST=$files/$linux_places" -P "$here/cmake/MakePlacesList.cmake"
stops "and another version's" "$linux_places isn't the list" check "$files"

for file in "$installer" "$archive"; do
    make_files
    printf 'x' >> "$files/$file"
    stops "$file changed after it was measured stops it" "The SHA-256 in $file.sha256" check "$files"
    stops "no update file names it" "The SHA-256 in $file.sha256" update-file "$files"
    stops "nor does a page" "The SHA-256 in $file.sha256" page "$files"
done

# --- The update file ---
make_files
release=https://github.com/someone/Phazite/releases
works "it writes the update file" update-file "$files"
same "it is JSON, of the version, its page and both downloads, with their sizes and their SHA-256s" "$(printf '%s\n' "$said" | jq -c .)" "$(
    jq -cn --arg release "$release" --arg installer "$(sha256_of "$installer")" --arg archive "$(sha256_of "$archive")" '{
        app: "Phazite", version: "1.2.3", notes: "\($release)/tag/v1.2.3",
        windows: { installer: "\($release)/download/v1.2.3/Phazite-1.2.3-Setup.exe", size: 38, sha256: $installer },
        linux: { archive: "\($release)/download/v1.2.3/Phazite-1.2.3-linux-x86_64.tar.xz", size: 36, sha256: $archive } }')"

# --- The page ---
works "it writes the page" page "$files"
holds "the page has the notes as they were written" "$said" "$first"
holds "it names the installer" "$said" "**$installer**"
holds "it has the installer's SHA-256" "$said" "$(sha256_of "$installer")"
holds "it names the archive" "$said" "**$archive**"
holds "it has the archive's SHA-256" "$said" "$(sha256_of "$archive")"
holds "it unpacks the archive" "$said" "tar -xf $archive"
holds "it starts the install.sh in it" "$said" "
Phazite-1.2.3-linux-x86_64/install.sh
"
check_line=$(printf '%s\n' "$said" | grep 'sha256sum' || true)
same "its check of the archive says that the archive is the original" "$(cd "$files" && sh -c "$check_line")" "$archive: OK"
lacks "nothing is left to fill in" "$said" "{{"

# --- The draft, with a stand-in for gh that keeps what it was asked ---
# Asked for the releases, it answers as gh does: GitHub's list, through the filter that --jq gives. It keeps what it is asked
# of a release twice: each word on a line ($ASKED), and each call ($ASKED.calls). A call that holds $FAILS_AT fails.
cat > "$work/bin/gh" <<'EOF'
#!/bin/sh
case $1 in
    api)
        case " $* " in *" --paginate repos/someone/Phazite/releases?per_page=100 "*) ;; *) echo "gh: Not Found (HTTP 404)" >&2; exit 1 ;; esac
        while [ "$1" != --jq ]; do shift; done
        jq -r "$2" "$RELEASES" ;;
    release)
        printf '%s\n' "$@" >> "$ASKED"
        echo "$*" >> "$ASKED.calls"

        if [ -n "${FAILS_AT:-}" ]; then
            case $* in *"$FAILS_AT"*) echo "HTTP 500" >&2; exit 1 ;; esac
        fi

        [ "$2" = create ] || exit 0
        while [ $# -gt 0 ]; do
            [ "$1" != --notes-file ] || cp "$2" "$ASKED.page"
            shift
        done
        echo "https://github.com/someone/Phazite/releases/tag/untagged-1" ;;
esac
EOF
chmod +x "$work/bin/gh"
PATH="$work/bin:$PATH"
ASKED="$work/asked"
RELEASES="$work/releases.json"
GITHUB_STEP_SUMMARY="$work/summary"
FAILS_AT=
export PATH ASKED RELEASES GITHUB_STEP_SUMMARY FAILS_AT
last_call="release upload v1.2.3 --repo someone/Phazite --clobber $files/phazite-update.json"

calls() { # what was asked of a release so far, a call to a line
    cat "$ASKED.calls" 2> /dev/null || true
}

release() { # one of v1.2.3's in GitHub's list: whether it is a draft, whether it is a pre-release, a line of its page
    printf '{ "tag_name": "v1.2.3", "draft": %s, "prerelease": %s, "body": "Its page.\\r\\n%s\\r\\n", "html_url": "%s" },' \
        "$1" "$2" "$3" https://github.com/someone/Phazite/releases/tag/untagged-2
}

released() { # GitHub's list, which always has other releases, two of them with a tag like this one's: v1.2.3's, if any
    cat > "$RELEASES" <<EOF
[
    { "tag_name": "v1.2.30", "draft": true, "prerelease": false },
    { "tag_name": "1.2.3", "draft": true, "prerelease": false },${1:-}
    { "tag_name": "v1.2.2", "draft": false, "prerelease": false }
]
EOF
}

released
works "it makes the draft" draft "$files"
given "a draft it is" --draft
given "only where the tag is on GitHub already" --verify-tag
given "of the version's tag" v1.2.3
given "in Phazite's repository" someone/Phazite
given "with the installer" "$files/$installer"
given "with its SHA-256" "$files/$installer.sha256"
given "with the archive" "$files/$archive"
given "with its SHA-256 too" "$files/$archive.sha256"
given "with the list of the functions of Windows' program" "$files/$windows_places"
given "with that of Linux'" "$files/$linux_places"
same "and last, by itself, with the update file" "$(calls | tail -n 1)" "$last_call"
lacks "which doesn't go up before" "$(calls | sed '$d')" phazite-update.json
same "the update file is as it writes it" "$(cat "$files/phazite-update.json")" "$(sh "$work/tools/release.sh" update-file "$files")"
same "with the page's text" "$(cat "$ASKED.page" 2> /dev/null || true)" "$(sh "$work/tools/release.sh" page "$files")"
holds "the run's summary leads to it" "$(cat "$GITHUB_STEP_SUMMARY" 2> /dev/null || true)" "https://github.com/someone/Phazite/releases/tag/untagged-1"

rm -f "$ASKED.calls"
FAILS_AT=$archive
stops "a draft that a failed upload left unfinished is said to be so" "The draft of v1.2.3 isn't finished" draft "$files"
lacks "it has no update file, which would name what isn't there" "$(calls)" phazite-update.json
FAILS_AT=phazite-update.json
stops "one that lacks the update file alone is said to be so too" "The draft of v1.2.3 isn't finished" draft "$files"
FAILS_AT=

# The job run again, with the draft it began there: of the same downloads, which its page names by their SHA-256s.
ours="SHA-256: $(sha256_of "$installer"), $(sha256_of "$archive")"
rm -f "$ASKED" "$ASKED.calls" "$ASKED.page" "$GITHUB_STEP_SUMMARY" "$files/phazite-update.json"
released "$(release true false "$ours")"
works "run again, it goes on with the draft it began" draft "$files"
given "it gives it its files" upload
given "that of the version's tag" v1.2.3
given "in Phazite's repository too" someone/Phazite
given "over what an upload left of them" --clobber
for file in "$installer" "$installer.sha256" "$archive" "$archive.sha256" "$windows_places" "$linux_places"; do
    given "$file" "$files/$file"
done
same "and the update file last here too" "$(calls | tail -n 1)" "$last_call"
lacks "not before" "$(calls | sed '$d')" phazite-update.json
same "the update file is written anew" "$(jq -r .version "$files/phazite-update.json")" 1.2.3
gone "it leaves its words" "$ASKED.page"
holds "the run's summary leads to that one" "$(cat "$GITHUB_STEP_SUMMARY" 2> /dev/null || true)" "https://github.com/someone/Phazite/releases/tag/untagged-2"
rm -f "$ASKED.calls"
FAILS_AT=$archive
stops "an upload that fails again is said to have" "The draft of v1.2.3 isn't finished" draft "$files"
lacks "and the update file waits for it" "$(calls)" phazite-update.json
FAILS_AT=

rm -f "$ASKED"
released "$(release true false "SHA-256: another")"
stops "another build's draft is left alone" "a draft of v1.2.3 already" draft "$files"
released "$(release true false "SHA-256: $(sha256_of "$installer"), another")"
stops "and so is one of this installer with another archive" "a draft of v1.2.3 already" draft "$files"
released "$(release true false "SHA-256: another, $(sha256_of "$archive")")"
stops "and one of this archive with another installer" "a draft of v1.2.3 already" draft "$files"
released '{ "tag_name": "v1.2.3", "draft": true, "prerelease": false, "body": null, "html_url": "https://example.com" },'
stops "and so is one without a word" "a draft of v1.2.3 already" draft "$files"
released "$(release true false "$ours")$(release true false "SHA-256: another")"
stops "and so are two, whosever they are" "a draft of v1.2.3 already" draft "$files"
released "$(release false false "$ours")"
stops "and so is a release that is out" "is published already" draft "$files"
released "$(release false true "$ours")"
stops "and one that is out as a pre-release" "is published already" draft "$files"
released "$(release true false "$ours")$(release false false "SHA-256: another")"
stops "and one that is out beside a draft" "is published already" draft "$files"
released
rm "$files/$archive.sha256"
stops "files that aren't whole make no draft" "has no $archive.sha256" draft "$files"
make_files
gone "nothing was asked of GitHub for any of them" "$ASKED"

# --- A version nobody wrote about ---
sed 's/^## Phazite 1.2.3 .*/## Something else/' "$work/docs/changelog.md" > "$work/changed"
mv "$work/changed" "$work/docs/changelog.md"
stops "a version with no notes stops it, naming the heading" '"## Phazite 1.2.3"' notes
stops "no page is made of it" "says nothing of 1.2.3" page "$files"
stops "nor a draft" "says nothing of 1.2.3" draft "$files"
gone "nothing was asked of GitHub" "$ASKED"

reached_the_end=yes

if [ "$failures" -gt 0 ]; then
    echo "$failures of the release script's checks failed."
    exit 1
fi

echo "The release script does what it says."
