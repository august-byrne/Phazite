#!/bin/sh
# Tries tools/release.sh on a made-up repository, with made-up files and a stand-in for GitHub's command line, so that what
# runs for real only on a version's tag is seen to work on every push (CI's Checks job runs this). Nothing leaves this
# computer. The update file is written by the script that writes the real one (cmake/WriteUpdateFile.cmake).
# Exits with 1 if anything wasn't as it should be, each on a line that starts with FAILED.
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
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

files="$work/files"
make_files() {
    rm -rf "$files"
    mkdir -p "$files"
    printf 'an installer, as far as this test goes' > "$files/Phazite-1.2.3-Setup.exe"
    cmake "-DINSTALLER=$files/Phazite-1.2.3-Setup.exe" -DVERSION=1.2.3 -DSOURCE_URL=https://github.com/someone/Phazite \
        -P "$here/cmake/WriteUpdateFile.cmake" > /dev/null 2>&1
    printf ' Phazite\n\n Timestamp is 6b34f151 (Mon Jan 01 12:00:00 2029)\n' > "$work/Phazite.map"
    cmake "-DMAP=$work/Phazite.map" "-DLIST=$files/Phazite-1.2.3-places.gz" -P "$here/cmake/MakePlacesList.cmake" > /dev/null 2>&1
}

change() { # a file, what sed does to it
    sed "$2" "$files/$1" > "$work/changed"
    mv "$work/changed" "$files/$1"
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
works "files made as the installer target makes them pass" check "$files"

change phazite-update.json 's/$/\r/'
change Phazite-1.2.3-Setup.exe.sha256 's/$/\r/'
works "so do they with Windows' line ends" check "$files"

make_files
rm "$files/phazite-update.json"
stops "a missing update file stops it" "has no phazite-update.json" check "$files"

make_files
rm "$files/Phazite-1.2.3-places.gz"
stops "so does a missing list of the program's functions" "has no Phazite-1.2.3-places.gz" check "$files"

make_files
printf 'x' > "$files/Phazite-1.2.3-places.gz"
stops "and a file by its name that is none" "isn't the map that the linker wrote" check "$files"

make_files
printf 'x' >> "$files/Phazite-1.2.3-Setup.exe"
stops "an installer that changed after it was measured stops it" "The SHA-256 in Phazite-1.2.3-Setup.exe.sha256" check "$files"

make_files
change phazite-update.json 's/"size": .*,/"size": 7,/'
stops "another size stops it" "The update file's size" check "$files"

make_files
change phazite-update.json 's/"version": "1.2.3"/"version": "1.2.4"/'
stops "another version stops it" "The update file's version" check "$files"

make_files
change phazite-update.json 's#github.com/someone/Phazite/releases/download#example.com/releases/download#'
stops "an installer from elsewhere stops it" "The update file's installer" check "$files"

# --- The page ---
make_files
works "it writes the page" page "$files"
holds "the page has the notes as they were written" "$said" "$first"
holds "it names the installer" "$said" "**Phazite-1.2.3-Setup.exe**"
holds "it has the installer's SHA-256" "$said" "$(sha256sum "$files/Phazite-1.2.3-Setup.exe" | cut -d ' ' -f 1)"
lacks "nothing is left to fill in" "$said" "{{"

# --- The draft, with a stand-in for gh that keeps what it was asked ---
# Asked for the releases, it answers as gh does: GitHub's list, through the filter that --jq gives.
cat > "$work/bin/gh" <<'EOF'
#!/bin/sh
case $1 in
    api)
        case " $* " in *" --paginate repos/someone/Phazite/releases?per_page=100 "*) ;; *) echo "gh: Not Found (HTTP 404)" >&2; exit 1 ;; esac
        while [ "$1" != --jq ]; do shift; done
        jq -r "$2" "$RELEASES" ;;
    release)
        printf '%s\n' "$@" > "$ASKED"
        [ -z "${UPLOAD_FAILS:-}" ] || { echo "HTTP 500" >&2; exit 1; }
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
export PATH ASKED RELEASES GITHUB_STEP_SUMMARY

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
given "with the installer" "$files/Phazite-1.2.3-Setup.exe"
given "with its SHA-256" "$files/Phazite-1.2.3-Setup.exe.sha256"
given "with the update file" "$files/phazite-update.json"
given "with the list of the program's functions" "$files/Phazite-1.2.3-places.gz"
same "with the page's text" "$(cat "$ASKED.page" 2> /dev/null || true)" "$(sh "$work/tools/release.sh" page "$files")"
holds "the run's summary leads to it" "$(cat "$GITHUB_STEP_SUMMARY" 2> /dev/null || true)" "https://github.com/someone/Phazite/releases/tag/untagged-1"

UPLOAD_FAILS=yes
export UPLOAD_FAILS
stops "a draft that a failed upload left unfinished is said to be so" "The draft of v1.2.3 isn't finished" draft "$files"
unset UPLOAD_FAILS

# The job run again, with the draft it began there: of the same installer, which its page names by its SHA-256.
ours=$(sha256sum "$files/Phazite-1.2.3-Setup.exe" | cut -d ' ' -f 1)
rm "$ASKED" "$ASKED.page" "$GITHUB_STEP_SUMMARY"
released "$(release true false "SHA-256: $ours")"
works "run again, it goes on with the draft it began" draft "$files"
given "it gives it its files" upload
given "that of the version's tag" v1.2.3
given "in Phazite's repository too" someone/Phazite
given "over what an upload left of them" --clobber
given "the installer" "$files/Phazite-1.2.3-Setup.exe"
given "its SHA-256" "$files/Phazite-1.2.3-Setup.exe.sha256"
given "the update file" "$files/phazite-update.json"
given "the list of the program's functions" "$files/Phazite-1.2.3-places.gz"
gone "it leaves its words" "$ASKED.page"
holds "the run's summary leads to that one" "$(cat "$GITHUB_STEP_SUMMARY" 2> /dev/null || true)" "https://github.com/someone/Phazite/releases/tag/untagged-2"
UPLOAD_FAILS=yes
export UPLOAD_FAILS
stops "an upload that fails again is said to have" "The draft of v1.2.3 isn't finished" draft "$files"
unset UPLOAD_FAILS

rm -f "$ASKED"
released "$(release true false "SHA-256: another")"
stops "another build's draft is left alone" "a draft of v1.2.3 already" draft "$files"
released '{ "tag_name": "v1.2.3", "draft": true, "prerelease": false, "body": null, "html_url": "https://example.com" },'
stops "and so is one without a word" "a draft of v1.2.3 already" draft "$files"
released "$(release true false "SHA-256: $ours")$(release true false "SHA-256: another")"
stops "and so are two, whosever they are" "a draft of v1.2.3 already" draft "$files"
released "$(release false false "SHA-256: $ours")"
stops "and so is a release that is out" "is published already" draft "$files"
released "$(release false true "SHA-256: $ours")"
stops "and one that is out as a pre-release" "is published already" draft "$files"
released "$(release true false "SHA-256: $ours")$(release false false "SHA-256: another")"
stops "and one that is out beside a draft" "is published already" draft "$files"
released
change phazite-update.json 's/"size": .*,/"size": 7,/'
stops "files that don't match make no draft" "The update file's size" draft "$files"
make_files
gone "nothing was asked of GitHub for any of them" "$ASKED"

# --- A version nobody wrote about ---
sed 's/^## Phazite 1.2.3 .*/## Something else/' "$work/docs/changelog.md" > "$work/changed"
mv "$work/changed" "$work/docs/changelog.md"
stops "a version with no notes stops it, naming the heading" '"## Phazite 1.2.3"' notes
stops "no page is made of it" "says nothing of 1.2.3" page "$files"
stops "nor a draft" "says nothing of 1.2.3" draft "$files"
gone "nothing was asked of GitHub" "$ASKED"

if [ "$failures" -gt 0 ]; then
    echo "$failures of the release script's checks failed."
    exit 1
fi

echo "The release script does what it says."
