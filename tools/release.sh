#!/bin/sh
# Makes a version's release on GitHub: a draft, which only the repository's owner sees until they publish it
# (docs/releasing.md). The version is the one CMakeLists.txt builds. CI runs it (.github/workflows/ci.yml): check on every
# installer and every Linux archive it builds, so that a tag finds nothing new, and draft on a version's tag, once every
# other job has passed.
#
# A folder is named from the repository's root.
#
#   sh tools/release.sh version               the version CMakeLists.txt builds
#   sh tools/release.sh notes                 what is new in it: the text under its heading in docs/changelog.md,
#                                             "## Phazite <version>", with links that work outside the repository
#   sh tools/release.sh check <folder>        whether the folder holds what a release carries of Windows and of Linux: the
#                                             download (the installer, the archive), its SHA-256 (.sha256), and the list of
#                                             its program's functions, by which its crash reports are read
#   sh tools/release.sh check <folder> linux  the same of one of them, windows or linux
#   sh tools/release.sh update-file <folder>  the release's update file (phazite-update.json), which Phazite's update check
#                                             (src/services/Updates.h) and the website read: where its downloads are, with
#                                             their sizes and their SHA-256s
#   sh tools/release.sh page <folder>         its page: packaging/release-page.md with the notes and the files' names
#   sh tools/release.sh draft <folder>        check, then the draft, made with GitHub's command line (gh, signed in), or
#                                             finished, if an earlier run with these downloads began it
#
# It exits with 1 and says why when something isn't as it should be. tools/test-release.sh tries all of it on made-up files.
set -eu

cd "$(dirname "$0")/.."

stop() {
    # On GitHub, as an annotation, which shows on the run's page (its runner reads them from this stream too).
    if [ -n "${GITHUB_ACTIONS:-}" ]; then before='::error title=Release::'; else before='release: '; fi
    printf '%s%s\n' "$before" "$*" >&2
    exit 1
}

version=$(sed -n 's/^project(Phazite VERSION \([0-9][0-9.]*\)[ )].*/\1/p' CMakeLists.txt)
repository=$(sed -n 's/^set(PHAZITE_SOURCE_URL "\(.*\)")$/\1/p' CMakeLists.txt)

# Three numbers: what the website takes (scripts/sync.mjs in phazite-site), and what the update check compares.
printf '%s\n' "$version" | grep -qE '^[0-9]+\.[0-9]+\.[0-9]+$' || stop "CMakeLists.txt's version, \"$version\", isn't three numbers."
[ -n "$repository" ] || stop "CMakeLists.txt doesn't say where Phazite's source code is (PHAZITE_SOURCE_URL)."

tag="v$version"
installer="Phazite-$version-Setup.exe"
archive="Phazite-$version-linux-x86_64.tar.xz"

# The lists for tools/read-crash.pl (cmake/MakePlacesList.cmake), of Windows' program and of Linux'.
windows_places="Phazite-$version-places.gz"
linux_places="${archive%.tar.xz}-places.gz"

# The changelog's text for this version, from under its heading to the next one, without the blank lines around it. Its links
# to the repository's files become addresses of those files at the tag, as GitHub shows a release's page outside them.
notes() {
    text=$(tr -d '\r' < docs/changelog.md | awk -v version="$version" '
        /^## / { inside = ($0 == "## Phazite " version || index ($0, "## Phazite " version " ") == 1); next }
        ! inside { next }
        /[^ \t]/ { while (blank > 0) { print ""; blank-- } print; started = 1; next }
        started { blank++ }')

    [ -n "$text" ] || stop "docs/changelog.md says nothing of $version: write what is new in it under a heading \"## Phazite $version\" (docs/releasing.md)."

    printf '%s\n' "$text" | sed -E \
        -e "s#\]\(\.\./([^)]*)\)#](/\1)#g" \
        -e "s#\]\(([^):/\#][^):]*)\)#](/docs/\1)#g" \
        -e "s#\]\(/([^)]*)\)#]($repository/blob/$tag/\1)#g"
}

expect() { # what, what it is, what it should be
    [ "$2" = "$3" ] || stop "$1 is \"$2\", not \"$3\"."
}

sha256_of() {
    sha256sum "$1" | cut -d ' ' -f 1 | tr -d '\\'
}

size_of() {
    wc -c < "$1" | tr -d ' '
}

check_system() { # a folder, windows or linux
    case $2 in
        windows) download=$installer places=$windows_places target="the installer target of windows-release" ;;
        linux) download=$archive places=$linux_places target="the archive target of linux-release" ;;
        *) stop "\"$2\" is neither windows nor linux." ;;
    esac

    for file in "$download" "$download.sha256" "$places"; do
        [ -s "$1/$file" ] || stop "$1 has no $file: build $target."
    done

    sha256=$(sha256_of "$1/$download")
    expect "The SHA-256 in $download.sha256" "$(tr -d '\r' < "$1/$download.sha256")" "$sha256  $download"

    # How each list begins: Windows' as the linker's map, Linux' with a line of its own.
    case $2:$(gzip -dc "$1/$places" 2> /dev/null | head -n 5) in
        windows:*"Timestamp is"*) ;;
        linux:"Phazite $version, build "*) ;;
        *) stop "$places isn't the list of $download's functions (cmake/MakePlacesList.cmake)." ;;
    esac

    echo "$1 has $download, $(size_of "$1/$download") bytes, SHA-256 $sha256."
}

check() { # a folder, and the system, if it is for one
    for system in ${2:-windows linux}; do
        check_system "$1" "$system"
    done
}

update_file() {
    cat <<EOF
{
    "app": "Phazite",
    "version": "$version",
    "notes": "$repository/releases/tag/$tag",
    "windows": {
        "installer": "$repository/releases/download/$tag/$installer",
        "size": $(size_of "$1/$installer"),
        "sha256": "$(sha256_of "$1/$installer")"
    },
    "linux": {
        "archive": "$repository/releases/download/$tag/$archive",
        "size": $(size_of "$1/$archive"),
        "sha256": "$(sha256_of "$1/$archive")"
    }
}
EOF
}

page() {
    text=$(notes)

    # The notes go in through the environment: awk would read a backslash in a variable's value as the start of an escape.
    NOTES=$text awk -v version="$version" -v repository="$repository" \
        -v installer="$installer" -v installer_sha256="$(sha256_of "$1/$installer")" \
        -v archive="$archive" -v archive_folder="${archive%.tar.xz}" -v archive_sha256="$(sha256_of "$1/$archive")" '
        $0 == "{{notes}}" { print ENVIRON["NOTES"]; next }
        {
            gsub (/\{\{version\}\}/, version)
            gsub (/\{\{repository\}\}/, repository)
            gsub (/\{\{installer\}\}/, installer)
            gsub (/\{\{installer-sha256\}\}/, installer_sha256)
            gsub (/\{\{archive\}\}/, archive)
            gsub (/\{\{archive-folder\}\}/, archive_folder)
            gsub (/\{\{archive-sha256\}\}/, archive_sha256)
            print
        }' packaging/release-page.md
}

draft() {
    check "$1"

    folder=$1
    update_file "$folder" > "$folder/phazite-update.json"

    # What the draft carries, but for the update file, which goes up last: a draft that has it has all that it names.
    set -- "$folder/$installer" "$folder/$installer.sha256" "$folder/$archive" "$folder/$archive.sha256" \
        "$folder/$windows_places" "$folder/$linux_places"
    github=${repository#https://github.com/}
    unfinished="The draft of $tag isn't finished. Run this job again: it goes on with the one it began."

    # The tag's releases on GitHub, one to a line: whether it is a draft, whether its page names these downloads, its address.
    names_both="contains(\"$(sha256_of "$folder/$installer")\") and contains(\"$(sha256_of "$folder/$archive")\")"
    found=$(gh api --paginate "repos/$github/releases?per_page=100" \
        --jq ".[] | select(.tag_name == \"$tag\") | \"\\(.draft) \\(.body // \"\" | $names_both) \\(.html_url)\"")

    if [ -z "$found" ]; then
        body=$(mktemp)
        trap 'rm -f "$body"' EXIT
        page "$folder" > "$body"
        address=$(gh release create "$tag" --repo "$github" --draft --verify-tag --title "Phazite $version" \
            --notes-file "$body" "$@") || stop "$unfinished"
    elif printf '%s\n' "$found" | grep -q '^false '; then
        # One that is out is never changed: Phazite's update check and the website know its downloads by their SHA-256s.
        stop "$tag is published already. A release's files never change: build a new version (docs/releasing.md)."
    elif [ "$(printf '%s\n' "$found" | wc -l)" -eq 1 ] && [ "${found#true true }" != "$found" ]; then
        # That of these downloads: where a file's upload fails, gh leaves the draft it has begun, which looks whole but for it.
        # Its words stay, as they may be the owner's by now.
        address=${found#true true }
        gh release upload "$tag" --repo "$github" --clobber "$@" || stop "$unfinished"
    else
        stop "There is a draft of $tag already, of another build. Delete it on the releases page, then run this job again."
    fi

    gh release upload "$tag" --repo "$github" --clobber "$folder/phazite-update.json" || stop "$unfinished"

    echo "The draft of Phazite $version: $address"
    [ -z "${GITHUB_STEP_SUMMARY:-}" ] || cat >> "$GITHUB_STEP_SUMMARY" <<EOF
## Phazite $version is ready to publish

[Open the draft]($address). Nobody else sees it until you publish it: [how to]($repository/blob/$tag/docs/releasing.md).
EOF
}

case ${1:-} in
    version) echo "$version" ;;
    notes) notes ;;
    check | update-file | page | draft)
        [ -d "${2:-}" ] || stop "$1 needs the folder with the release's files."

        case $1 in
            check) check "$2" "${3:-}" ;;
            update-file)
                check "$2" > /dev/null
                update_file "$2" ;;
            page)
                check "$2" > /dev/null
                page "$2" ;;
            draft) draft "$2" ;;
        esac ;;
    *) stop "say what to do: version, notes, check, update-file, page or draft (the top of tools/release.sh)." ;;
esac
