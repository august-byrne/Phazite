#!/bin/sh
# Makes a version's release on GitHub: a draft, which only the repository's owner sees until they publish it
# (docs/releasing.md). The version is the one CMakeLists.txt builds. CI runs it (.github/workflows/ci.yml): check on every
# installer it builds, so that a tag finds nothing new, and draft on a version's tag, once every other job has passed.
#
# A folder is named from the repository's root.
#
#   sh tools/release.sh version          the version CMakeLists.txt builds
#   sh tools/release.sh notes            what is new in it: the text under its heading in docs/changelog.md,
#                                        "## Phazite <version>", with links that work outside the repository
#   sh tools/release.sh check <folder>   whether the folder holds what a release carries, each file as the others say:
#                                        the installer, its SHA-256 (.sha256), the update file (phazite-update.json), and
#                                        the list of its program's functions, by which its crash reports are read
#   sh tools/release.sh page <folder>    the release's page: packaging/release-page.md with the notes and the files' names
#   sh tools/release.sh draft <folder>   check, then the draft, made with GitHub's command line (gh, signed in), or finished,
#                                        if an earlier run of this installer's began it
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
places="Phazite-$version-places.gz" # for tools/read-crash.pl (cmake/MakePlacesList.cmake)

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

# A value of the update file, which cmake/WriteUpdateFile.cmake writes one to a line.
update_value() {
    tr -d '\r' < "$1/phazite-update.json" | sed -n "s/^ *\"$2\": *\"\{0,1\}\([^\",]*\)\"\{0,1\},\{0,1\}\$/\1/p"
}

expect() { # what, what it is, what it should be
    [ "$2" = "$3" ] || stop "$1 is \"$2\", not \"$3\"."
}

sha256_of() {
    sha256sum "$1" | cut -d ' ' -f 1 | tr -d '\\'
}

check() {
    for file in "$installer" "$installer.sha256" phazite-update.json "$places"; do
        [ -s "$1/$file" ] || stop "$1 has no $file: build the installer target of windows-release."
    done

    sha256=$(sha256_of "$1/$installer")
    size=$(wc -c < "$1/$installer" | tr -d ' ')
    expect "The SHA-256 in $installer.sha256" "$(tr -d '\r' < "$1/$installer.sha256")" "$sha256  $installer"
    expect "The update file's app" "$(update_value "$1" app)" Phazite
    expect "The update file's version" "$(update_value "$1" version)" "$version"
    expect "The update file's page" "$(update_value "$1" notes)" "$repository/releases/tag/$tag"
    expect "The update file's installer" "$(update_value "$1" installer)" "$repository/releases/download/$tag/$installer"
    expect "The update file's size" "$(update_value "$1" size)" "$size"
    expect "The update file's SHA-256" "$(update_value "$1" sha256)" "$sha256"
    gzip -dc "$1/$places" 2> /dev/null | grep -q "Timestamp is" || stop "$places isn't the map that the linker wrote of Phazite."
}

page() {
    text=$(notes)

    # The notes go in through the environment: awk would read a backslash in a variable's value as the start of an escape.
    NOTES=$text awk -v version="$version" -v installer="$installer" -v sha256="$(sha256_of "$1/$installer")" -v repository="$repository" '
        $0 == "{{notes}}" { print ENVIRON["NOTES"]; next }
        {
            gsub (/\{\{version\}\}/, version)
            gsub (/\{\{installer\}\}/, installer)
            gsub (/\{\{sha256\}\}/, sha256)
            gsub (/\{\{repository\}\}/, repository)
            print
        }' packaging/release-page.md
}

draft() {
    check "$1"

    folder=$1
    set -- "$folder/$installer" "$folder/$installer.sha256" "$folder/phazite-update.json" "$folder/$places" # what the draft carries
    github=${repository#https://github.com/}
    unfinished="The draft of $tag isn't finished. Run this job again: it goes on with the one it began."

    # The tag's releases on GitHub, one to a line: whether it is a draft, whether its page names this installer, its address.
    found=$(gh api --paginate "repos/$github/releases?per_page=100" \
        --jq ".[] | select(.tag_name == \"$tag\") | \"\\(.draft) \\(.body // \"\" | contains(\"$sha256\")) \\(.html_url)\"")

    if [ -z "$found" ]; then
        body=$(mktemp)
        trap 'rm -f "$body"' EXIT
        page "$folder" > "$body"
        address=$(gh release create "$tag" --repo "$github" --draft --verify-tag --title "Phazite $version" \
            --notes-file "$body" "$@") || stop "$unfinished"
    elif printf '%s\n' "$found" | grep -q '^false '; then
        # One that is out is never changed: Phazite's update check and the website know its installer by its SHA-256.
        stop "$tag is published already. A release's files never change: build a new version (docs/releasing.md)."
    elif [ "$(printf '%s\n' "$found" | wc -l)" -eq 1 ] && [ "${found#true true }" != "$found" ]; then
        # This installer's: where a file's upload fails, gh leaves the draft it has begun, which looks whole but for that file.
        # Its words stay, as they may be the owner's by now.
        address=${found#true true }
        gh release upload "$tag" --repo "$github" --clobber "$@" || stop "$unfinished"
    else
        stop "There is a draft of $tag already, of another build. Delete it on the releases page, then run this job again."
    fi

    echo "The draft of Phazite $version: $address"
    [ -z "${GITHUB_STEP_SUMMARY:-}" ] || cat >> "$GITHUB_STEP_SUMMARY" <<EOF
## Phazite $version is ready to publish

[Open the draft]($address). Nobody else sees it until you publish it: [how to]($repository/blob/$tag/docs/releasing.md).
EOF
}

case ${1:-} in
    version) echo "$version" ;;
    notes) notes ;;
    check | page | draft)
        [ -d "${2:-}" ] || stop "$1 needs the folder with the release's files."
        "$1" "$2"
        [ "$1" != check ] || echo "$2 holds the release of Phazite $version: $installer, $size bytes, SHA-256 $sha256." ;;
    *) stop "say what to do: version, notes, check, page or draft (the top of tools/release.sh)." ;;
esac
