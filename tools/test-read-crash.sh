#!/bin/sh
# Tries tools/read-crash.pl on made-up lists and reports, so that a crash report of Phazite's can be read on the day that one
# comes (CI's Checks job runs this). With the tests' crash program (tests/CrashProgram.cpp), and on Windows the map that the
# linker wrote of it, it makes the program's list as a release's is made (cmake/MakePlacesList.cmake), crashes the program, and
# sees that its report's places get their functions' names (CI's Windows and Linux jobs run this).
#
#   sh tools/test-read-crash.sh [<crash program> [<its map>]]
#
# Exits with 1 if anything wasn't as it should be, each on a line that starts with FAILED.
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
if command -v cygpath > /dev/null; then work=$(cygpath -m "$work"); fi # a path that the crash program understands too
failures=0

report() { # what, whether it holds (0 as an exit code does)
    if [ "$2" -eq 0 ]; then
        echo "ok      $1"
    else
        echo "FAILED  $1"
        failures=$((failures + 1))
    fi
}

same() { # what, a text, what it should be
    if [ "$2" = "$3" ]; then
        report "$1" 0
    else
        report "$1" 1
        printf '%s\n' "$2" | sed 's/^/        /'
    fi
}

read_crash() { perl "$here/tools/read-crash.pl" "$@" 2>&1; }

stops() { # what, a text its reason holds, then the tool's arguments
    what=$1 reason=$2
    shift 2
    rc=0
    said=$(read_crash "$@" < /dev/null) || rc=$?

    case $rc:$said in
        1:*"$reason"*) report "$what" 0 ;;
        *)
            report "$what" 1
            printf '        ended with %s, saying: %s\n' "$rc" "$said" ;;
    esac
}

# A report as Phazite writes one: its build, then its places.
make_report() {
    printf 'Phazite crash report\n\nVersion: 1.2.3 (%s)\nSystem: Linux\nDay: 2029-01-01\nOpen for: 5 minutes\n' "$1"
    printf 'What happened: access violation reading 0x18\nThread: message thread\n\nWhere:\n'
    shift
    printf '  %s\n' "$@"
}

# --- A list as it is made on Linux ---
cat > "$work/linux.txt" <<'END'
Phazite 1.2.3, build 0123456789
0000000000000010 b a value, no function
0000000000001000 T main
0000000000001100 t phazite::(anonymous namespace)::paint(juce::Graphics&, int)
0000000000001180 r a table, no function
0000000000001200 W juce::File::File(juce::String const&)
0000000000001200 W juce::File::File(juce::String const&)
0000000000001300 T phazite::stop()
0000000000001300 T phazite::end()
0000000000001300 W phazite::leave()
END
gzip -c "$work/linux.txt" > "$work/linux.gz"
make_report 0123456789 Phazite+0x1200 libc.so.6+0x1200 Phazite+0x1200 "(in no file)" Phazite+0x11ff Phazite+0x1010 Phazite+0x1310 \
    Phazite+0xfff > "$work/linux-report.txt"

expected=$(make_report 0123456789 \
    "Phazite+0x1200              juce::File::File(juce::String const&) + 0x0" \
    "libc.so.6+0x1200" \
    "Phazite+0x1200              phazite::(anonymous namespace)::paint(juce::Graphics&, int) + 0x100" \
    "(in no file)" \
    "Phazite+0x11ff              phazite::(anonymous namespace)::paint(juce::Graphics&, int) + 0xff" \
    "Phazite+0x1010              main + 0x10" \
    "Phazite+0x1310              phazite::stop() + 0x10 (or one of 2 others with the same code)" \
    "Phazite+0xfff")
same "a report from Linux gets its functions' names" "$(read_crash "$work/linux.gz" "$work/linux-report.txt")" "$expected"
same "a list that isn't compressed does too" "$(read_crash "$work/linux.txt" "$work/linux-report.txt")" "$expected"
same "a report is read as it is pasted" "$(read_crash "$work/linux.gz" < "$work/linux-report.txt")" "$expected"

make_report 0123456789 "Some Overlay.so+0x1200" Phazite+0x1200 > "$work/spaces.txt"
same "a file's name may have spaces in it" "$(read_crash "$work/linux.gz" "$work/spaces.txt")" "$(make_report 0123456789 \
    "Some Overlay.so+0x1200" \
    "Phazite+0x1200              phazite::(anonymous namespace)::paint(juce::Graphics&, int) + 0x100")"

# --- A list as Visual C++'s linker writes it ---
cat > "$work/windows.txt" <<'END'
 Phazite

 Timestamp is 6b34f151 (Mon Jan 01 12:00:00 2029)

 Preferred load address is 0000000140000000

 Start         Length     Name                   Class
 0001:00000000 00000400H .text$mn                CODE
 0001:00000400 00000100H .text$x                 CODE
 0002:00000000 00000100H .rdata                  DATA

  Address         Publics by Value              Rva+Base               Lib:Object

 0000:00000000       __guard_flags              0000000000000000     <absolute>
 0001:00000000       ?paint@Playlist@ui@phazite@@UEAAXAEAVGraphics@juce@@@Z 0000000140001000 f   phazite_ui:Playlist.cpp.obj
 0001:00000100       ??0Playlist@ui@phazite@@QEAA@XZ 0000000140001100 f   phazite_ui:Playlist.cpp.obj
 0001:00000200       ??1Playlist@ui@phazite@@UEAA@XZ 0000000140001200 f   phazite_ui:Playlist.cpp.obj
 0001:00000300       ?go@File@Inner@1juce@@QEAAXXZ 0000000140001300 f i juce.obj
 0001:00000400       ??$twice@H@phazite@@YAHH@Z 0000000140001400 f   phazite_ui:Playlist.cpp.obj
 0002:00000010       ??_7Playlist@ui@phazite@@6B@ 0000000140002010     phazite_ui:Playlist.cpp.obj

 entry point at        0001:00000380

 Static symbols

 0001:00000080       ?hidden@?A0x1a2b3c4d@phazite@@YAXXZ 0000000140001080 f   phazite_ui:Playlist.cpp.obj
END
sed 's/$/\r/' "$work/windows.txt" | gzip -c > "$work/windows.gz"
make_report 6b34f151 Phazite.exe+0x1000 Phazite.exe+0x1080 Phazite.exe+0x1090 USER32.dll+0x1000 Phazite.exe+0x1110 Phazite.exe+0x1210 \
    Phazite.exe+0x1310 Phazite.exe+0x1410 | sed 's/$/\r/' > "$work/windows-report.txt"

same "a report from Windows gets its functions' names" "$(read_crash "$work/windows.gz" "$work/windows-report.txt")" "$(make_report 6b34f151 \
    "Phazite.exe+0x1000          phazite::ui::Playlist::paint + 0x0" \
    "Phazite.exe+0x1080          phazite::ui::Playlist::paint + 0x80" \
    "Phazite.exe+0x1090          phazite::(anonymous namespace)::hidden + 0x10" \
    "USER32.dll+0x1000" \
    "Phazite.exe+0x1110          phazite::ui::Playlist::Playlist + 0x10" \
    "Phazite.exe+0x1210          phazite::ui::Playlist::~Playlist + 0x10" \
    "Phazite.exe+0x1310          juce::File::Inner::File::go + 0x10" \
    "Phazite.exe+0x1410          ??\$twice@H@phazite@@YAHH@Z + 0x10")"

# --- What it refuses ---
stops "another build's list is refused" "take the list from the release" "$work/linux.gz" "$work/windows-report.txt"
stops "a file that is no list is refused" "isn't a list of places" "$work/linux-report.txt" "$work/linux-report.txt"
stops "a list that isn't there is refused" "can't be read" "$work/nothing.gz" "$work/linux-report.txt"
stops "a report that isn't there is refused" "can't be read" "$work/linux.gz" "$work/nothing.txt"
stops "a text that is no report is refused" "no crash report" "$work/linux.gz" "$work/linux.txt"
sed 's/ (0123456789)//' "$work/linux-report.txt" > "$work/no-build.txt"
stops "a report that names no build is refused" "says no build" "$work/linux.gz" "$work/no-build.txt"

# --- A real crash ---
if [ $# -gt 0 ]; then
    program=$1
    list="$work/program.gz"

    if [ $# -gt 1 ]; then
        cmake "-DMAP=$2" "-DLIST=$list" -P "$here/cmake/MakePlacesList.cmake"
    else
        cmake "-DPROGRAM=$program" -DVERSION=1.2.3 "-DLIST=$list" -P "$here/cmake/MakePlacesList.cmake"
    fi

    # Each way to go wrong, and the function that does (tests/CrashProgram.cpp).
    for way in read:readNothing call:callNothing divide:divideByNothing abort:callAbort stack:callForEver; do
        "$program" "$work/${way%%:*}.txt" "${way%%:*}" > "$work/told.txt" 2>&1 || true

        # Its report calls the program Phazite, as whatever has its crashes written does.
        name=$(basename "$program" .exe)
        sed -E "s/^  Phazite(\.exe)?\+/  $name\1+/" "$work/${way%%:*}.txt" > "$work/report.txt"
        said=$(read_crash "$list" "$work/report.txt") || true
        first=$(printf '%s\n' "$said" | grep -F "  $name" | head -n 1)

        case $first in
            *"${way#*:}"*) report "the crash \"${way%%:*}\" is named as ${way#*:}'s" 0 ;;
            *)
                report "the crash \"${way%%:*}\" is named as ${way#*:}'s" 1
                printf '%s\n' "$said" | sed 's/^/        /' ;;
        esac
    done
fi

[ "$failures" -eq 0 ] || exit 1
