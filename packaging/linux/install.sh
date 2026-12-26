#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Installs Phazite on Linux for the user who runs this, without administrator rights: the Phazite in the folder this file is
# in, a Phazite-<version>-linux-<processor> archive unpacked (cmake/LinuxInstall.cmake makes it). Phazite then has its place
# in the applications menu, and its projects open in it. It also runs from that folder without being installed: bin/phazite.
#
#   ./install.sh                                installs Phazite, or updates the one that is installed
#   ~/.local/lib/phazite/install.sh --uninstall takes it away; projects, presets, sounds and settings stay
#
# tools/test-linux-archive.sh tries all of it, in a home folder of its own.
set -eu

id=io.github.august_byrne.phazite
local=$HOME/.local
data=${XDG_DATA_HOME:-$local/share}
app=$local/lib/phazite
link=$local/bin/phazite
entry=applications/$id.desktop
icon=icons/hicolor/scalable/apps/$id.svg
types=mime/packages/$id.xml

stop() {
    printf '%s\n' "$*" >&2
    exit 1
}

# The desktop's lists of what is installed, made again where it has the programs that make them; it looks for new icons in a
# folder that changed.
tell_desktop() {
    if command -v update-desktop-database > /dev/null; then update-desktop-database -q "$data/applications" || true; fi
    if command -v update-mime-database > /dev/null; then update-mime-database "$data/mime" || true; fi
    if [ -d "$data/icons/hicolor" ]; then touch "$data/icons/hicolor"; fi
}

# What is there and isn't Phazite's stays: a folder without its program, and a file or a link of the user's own. Phazite's link
# is known by where in a home folder it leads, as that folder's path can be written in more ways than one.
link_is_phazites() { case $(readlink "$link" 2> /dev/null) in */.local/lib/phazite/Phazite) ;; *) return 1 ;; esac; }
[ ! -e "$app" ] || [ -f "$app/Phazite" ] || stop "$app isn't Phazite's. Move it away, then run this again."

# Takes Phazite out of the applications menu it is in: the one it was installed with, as XDG_DATA_HOME may be another now.
leave_menu() {
    if [ -f "$app/data-folder" ]; then data=$(cat "$app/data-folder"); fi
    rm -f "$data/$entry" "$data/$icon" "$data/$types"
    tell_desktop
}

# The Phazite that is installed reads its files as it runs. It is known by its program's file: its name is as it was started.
if [ -d "$app" ]; then
    installed=$(cd "$app" && pwd -P)/Phazite

    for program in /proc/[0-9]*/exe; do
        [ "$(readlink "$program" 2> /dev/null)" != "$installed" ] || stop "Phazite is open. Close it, then run this again."
    done
fi

if [ "${1:-}" = --uninstall ]; then
    [ -d "$app" ] || stop "Phazite isn't installed in $app."
    if link_is_phazites; then rm -f "$link"; fi
    leave_menu
    rm -rf "$app"
    echo "Phazite is uninstalled. Your projects, presets, sounds and settings are still here."
    exit 0
fi

[ $# -eq 0 ] || stop "Run it alone to install Phazite, or with --uninstall."

if [ -e "$link" ] || [ -L "$link" ]; then
    link_is_phazites || stop "$link isn't Phazite's. Move it away, then run this again."
fi

from=$(cd "$(dirname "$0")" && pwd)
[ -f "$from/lib/phazite/Phazite" ] || stop "$from has no Phazite to install. Run the install.sh of an archive you unpacked."

# The desktop entry's command, whose rules for these characters no home folder is likely to need.
case $link in *['"`$\%']*) stop "Phazite can't be installed in $local: its path has a character that a menu entry can't take." ;; esac

needs=$(LC_ALL=C ldd "$from/lib/phazite/Phazite" 2>&1) || stop "This Phazite is made for another kind of computer: $needs"

if printf '%s\n' "$needs" | grep -q 'not found'; then
    printf '%s\n' "$needs" | grep 'not found' >&2
    stop "This system lacks the libraries above, or has older ones than Phazite needs."
fi

# Beside the one that is installed first, so that a copy that fails leaves that one whole.
mkdir -p "$local/lib" "$local/bin" "$data/applications" "$data/${icon%/*}" "$data/${types%/*}"
rm -rf "$app.new"
cp -R "$from/lib/phazite" "$app.new"
cp "$from/install.sh" "$app.new/install.sh"
printf '%s\n' "$data" > "$app.new/data-folder"

# One that is in another menu leaves that one (in a shell of its own, as $data is where this one goes).
if [ -f "$app/data-folder" ] && [ "$(cat "$app/data-folder")" != "$data" ]; then (leave_menu); fi
rm -rf "$app"
mv "$app.new" "$app"

ln -sfn "$app/Phazite" "$link" # by its whole path, as the folder it is in may be a link itself
command=$(printf '%s' "$link" | sed 's/[&|]/\\&/g') # as sed writes it
sed "s|^Exec=phazite |Exec=\"$command\" |" "$from/share/$entry" > "$data/$entry"
cp "$from/share/$icon" "$data/$icon"
cp "$from/share/$types" "$data/$types"
tell_desktop
echo "Phazite is installed. Open it from your applications, or run $link."
