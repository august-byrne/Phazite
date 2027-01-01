#!/bin/sh
# Tries the archive of Phazite for Linux (cmake/LinuxInstall.cmake makes it) as somebody who downloaded it would: unpacks it,
# starts Phazite from there, installs it, starts what it installed, installs it once more over that, and uninstalls it; and
# then once more where somebody's programs and data are in folders of their own. And it crashes the installed Phazite, to see
# that the report of it can be read (tools/read-crash.pl) with the list beside the archive. All of it happens in a home folder
# made for it, which goes at the end: nothing of the user's is read or changed. Phazite's window shows for a moment, so it
# needs a display: on a machine without one, run it under xvfb-run. Close Phazite first.
#
#   sh tools/test-linux-archive.sh build/linux-release/archive/Phazite-0.1.0-linux-x86_64.tar.xz
#
# It exits with 1 when something isn't as it should be, and says what.
set -eu

[ -f "${1:-}" ] || { echo "Say which archive to try (the top of tools/test-linux-archive.sh)." >&2; exit 1; }
archive=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
tools=$(cd "$(dirname "$0")" && pwd)
name=$(basename "$archive" .tar.xz)
failed=0

check() { # what should be so, then the command that succeeds if it is
    what=$1
    shift
    if "$@"; then echo "ok      $what"; else echo "FAILED  $what"; failed=1; fi
}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# A home folder with a space and a letter past ASCII in its path, as one could have.
export HOME="$work/a höme"
unset XDG_DATA_HOME XDG_CONFIG_HOME XDG_CACHE_HOME XDG_STATE_HOME
mkdir "$HOME"
app=$HOME/.local/lib/phazite
data=$HOME/.local/share
id=io.github.august_byrne.phazite
from=$work/$name

# Whether Phazite starts, shows its window and quits by itself (src/app/Main.cpp: --smoke-test), started from another folder.
starts() { (cd / && "$@" --smoke-test); }

same_as_installed() { diff -r -x install.sh -x data-folder "$from/lib/phazite" "$app"; }

# What the desktop's lists say, where the programs that make them are here.
lists_type() { [ ! -f "$data/mime/globs2" ] || grep -q ":$1:\*$2\$" "$data/mime/globs2"; }
lists_entry() { [ ! -f "$data/applications/mimeinfo.cache" ] || grep -q "^$1=$id.desktop;" "$data/applications/mimeinfo.cache"; }
entry_is_valid() { ! command -v desktop-file-validate > /dev/null || desktop-file-validate "$data/applications/$id.desktop"; }

# Starts what the menu's entry starts, in a data folder.
entry_starts() { starts "$(sed -n 's/^Exec="\(.*\)" %f$/\1/p' "$1/applications/$id.desktop")"; }

# While the installed Phazite runs, here a shell in its place, install.sh says so and changes nothing.
waits_for_phazite_to_close() {
    cp "$(command -v sh)" "$app/Phazite"
    "$app/Phazite" -c 'while :; do sleep 1; done' &
    open=$!
    until [ "$(readlink "/proc/$open/exe")" = "$(cd "$app" && pwd -P)/Phazite" ]; do
        kill -0 "$open" || return 1
        sleep 0.1
    done
    said=$("$from/install.sh" 2>&1) && said="It installed: $said"
    kill "$open"
    wait "$open" 2> /dev/null || true
    [ "$said" = "Phazite is open. Close it, then run this again." ] || { echo "$said"; return 1; }
    cmp "$(command -v sh)" "$app/Phazite"
}

# Phazite started whole, in a home folder that nothing else looks at, and ended by a signal as a fault of its own would end it:
# its report's places are named with the list made with the archive, though the program has no symbols.
leaves_a_report() {
    ulimit -c 0
    HOME="$work/crashed" "$app/Phazite" > /dev/null 2>&1 &
    open=$!
    # Once it catches the signal (the 11th), which it does as soon as its report's file is open. A minute is plenty for that.
    tries=0
    until caught=$(sed -n 's/^SigCgt:[[:space:]]*//p' "/proc/$open/status") && [ $((0x${caught:-0} & 0x400)) -ne 0 ]; do
        tries=$((tries + 1))
        kill -0 "$open" && [ "$tries" -lt 600 ] || { echo "It catches no signal."; kill "$open"; return 1; }
        sleep 0.1
    done
    kill -s SEGV "$open"
    wait "$open" 2> /dev/null || true
    perl "$tools/read-crash.pl" "${archive%.tar.xz}-places.gz" "$(find "$work/crashed" -name Running.txt)" > "$work/report" 2>&1 || true
    grep -q ' juce::JUCEApplicationBase::main(.*) + 0x' "$work/report" || { cat "$work/report"; return 1; }
}

# A program of the user's own by Phazite's name, a link here: install.sh neither writes over it nor takes it away.
make_own_program() { mkdir -p "$HOME/.local/bin" && ln -sfn /bin/true "$HOME/.local/bin/phazite"; }
own_program_is_there() { [ "$(readlink "$HOME/.local/bin/phazite")" = /bin/true ]; }

leaves_own_program() {
    said=$("$from/install.sh" 2>&1) && said="It installed: $said"
    [ "$said" = "$HOME/.local/bin/phazite isn't Phazite's. Move it away, then run this again." ] || { echo "$said"; return 1; }
    own_program_is_there && [ ! -e "$app" ]
}

# The home folder's files, but for the desktop's lists (in mime/, all but the packages they are made of, and beside the menu's
# entries) and two caches of the system's: its fonts', and that of its settings, which JUCE asks for the display's scale.
nothing_left() {
    find "$HOME" ! -type d \( ! -path "$HOME/*/mime/*" -o -path "$HOME/*/mime/packages/*" \) ! -name mimeinfo.cache \
        ! -name intent.cache ! -path "$HOME/.cache/fontconfig/*" ! -path "$HOME/.cache/dconf/*" > "$work/left"
    cat "$work/left"
    [ ! -s "$work/left" ]
}

sha256_is_right() { (cd "$(dirname "$archive")" && sha256sum --check --quiet "$(basename "$archive").sha256"); }

check "the SHA-256 beside it is its own" sha256_is_right
check "all of it is in one folder, of its name" [ "$(tar -tf "$archive" | cut -d / -f 1 | sort -u)" = "$name" ]
check "it doesn't say who made it" [ "$(tar -tvf "$archive" | awk '{ print $2 }' | sort -u)" = 0/0 ]

tar -xf "$archive" -C "$work"
check "Phazite starts from where it was unpacked" starts "$from/bin/phazite"
make_own_program
check "it doesn't install over a program of the user's own" leaves_own_program
rm "$HOME/.local/bin/phazite"
check "it installs" "$from/install.sh"
check "what is installed is what the archive holds" same_as_installed
check "the installed Phazite starts by its name" starts env PATH="$HOME/.local/bin:$PATH" phazite
check "the menu's entry is as the desktop wants it" entry_is_valid
check "the menu's entry starts Phazite" entry_starts "$data"
check "its icon is there" [ -s "$data/icons/hicolor/scalable/apps/$id.svg" ]
check "projects open in it" lists_type application/x-phazite-project .phazite
check "projects are its own" lists_entry application/x-phazite-project
check "DAWproject files are offered to it" lists_entry application/x-dawproject
check "a crash of it leaves a report that can be read" leaves_a_report
check "it doesn't install over a Phazite that is open" waits_for_phazite_to_close
rm "$app/NOTICES.txt"
check "it installs over the one installed" "$from/install.sh"
check "the update is whole" same_as_installed
make_own_program
check "it uninstalls" "$from/install.sh" --uninstall
check "a program of the user's own is still there" own_program_is_there
rm "$HOME/.local/bin/phazite"
check "nothing of it is left" nothing_left

# Programs in a folder that .local/bin only leads to, as those who keep their settings in one place have them; and then the
# desktop's data in another folder too, which the terminal that Phazite is uninstalled from says nothing of.
mkdir -p "$HOME/settings/programs"
rmdir "$HOME/.local/bin"
ln -s "$HOME/settings/programs" "$HOME/.local/bin"
check "it installs where .local/bin leads elsewhere" "$from/install.sh"
check "that Phazite starts by its name" starts env PATH="$HOME/.local/bin:$PATH" phazite
check "it installs into another data folder" env XDG_DATA_HOME="$HOME/data" "$from/install.sh"
check "the entry there starts Phazite" entry_starts "$HOME/data"
check "the menu it was in before has it no more" [ ! -e "$data/applications/$id.desktop" ]
rm -rf "$from"
check "it uninstalls without the archive, its home written another way" env HOME="$HOME/" "$app/install.sh" --uninstall
rm "$HOME/.local/bin"
check "nothing of it is left in those folders" nothing_left

[ "$failed" = 0 ] || { echo "The archive isn't as it should be."; exit 1; }
echo "The archive is as it should be: $archive"
