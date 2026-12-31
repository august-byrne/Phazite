#!/usr/bin/perl
# SPDX-License-Identifier: AGPL-3.0-or-later
# Names the functions in a crash report of Phazite's (src/app/CrashWriter.h), which has numbers alone: for each call that led to
# where Phazite stopped, a file and a place in it. What is where in Phazite's own file is in a list that is made with the
# installer and with the Linux archive (cmake/MakePlacesList.cmake), and that a release carries. Each build has a list of its
# own, and a report fits that of the build it came from alone, which this checks.
#
#   perl tools/read-crash.pl <list> [<report>]
#
# The list is taken as it is (.gz). Without a report's file it reads what you paste, up to Ctrl+D. It prints the report with a
# function's name beside each place of Phazite's own. It exits with 1, saying why on stderr, if something isn't as it should be.
# tools/test-read-crash.sh tries it.
use strict;
use warnings;
no warnings 'portable'; # the places have 64 bits

binmode STDOUT; # the same lines on Windows
my $longestName = 160;

sub stop
{
    print STDERR "read-crash: @_\n";
    exit 1;
}

# --- The list: which program it is of, which build of that (the mark that a report has in brackets), and where each function
# begins, counted from the start of the program. ---
my ($listPath, $reportPath) = @ARGV;
defined $listPath && @ARGV <= 2 or stop ('say which list, and then which report (the top of tools/read-crash.pl).');

# By gzip, not a module of Perl's, which the Perl that comes with Git on Windows may lack. With -f it takes a list as it was
# before it was compressed, too.
open (my $unpacked, '-|', 'gzip', '-cdf', '--', $listPath) or stop ("there is no gzip to read $listPath with: $!");
my $text = do { local $/; <$unpacked> };
close ($unpacked) && defined $text or stop ("$listPath can't be read.");

my ($program, $mark, %names);

# As cmake/MakePlacesList.cmake writes it on Linux: a line that says what it is, then nm's, a symbol each.
if ($text =~ /\A(\S+) \S+, build ([0-9a-f]+)\r?\n/)
{
    ($program, $mark) = ($1, $2);
    push @{$names{hex $1}}, $2 while $text =~ /^([0-9a-f]{16}) [tTwWi] (.+?)\r?$/mg;
}
# As Visual C++'s linker writes it: the program's name and when it was made, the parts of its file, which hold code or data, then
# a symbol in each line, with its part and its address.
elsif ($text =~ /\A\s*(\S+)\s+Timestamp is ([0-9a-f]+) .*?^\s*Preferred load address is ([0-9a-f]{16})\s*$/ims)
{
    ($program, $mark) = ($1, lc $2);
    my $start = hex $3;
    my %isCode;
    $isCode{$1} = 1 while $text =~ /^ *([0-9a-f]{4}):[0-9a-f]{8} +[0-9a-f]+H +\S+ +CODE\s*$/img;

    while ($text =~ /^ *([0-9a-f]{4}):[0-9a-f]{8} +(\S+) +([0-9a-f]{16})\s/img)
    {
        push @{$names{hex ($3) - $start}}, makeReadable ($2) if $isCode{$1};
    }
}
else
{
    stop ("$listPath isn't a list of places (cmake/MakePlacesList.cmake).");
}

my @starts = sort { $a <=> $b } keys %names;
@starts or stop ("$listPath names no functions.");

# A function's name as Visual C++ writes it, "?paint@Playlist@ui@phazite@@..." with what it takes and returns, as one reads it:
# "phazite::ui::Playlist::paint". One that is no plain name, such as an operator's, a template's or a lambda's, stays as it is.
sub makeReadable
{
    my $name = shift;
    $name =~ /\A\?(?:\?([01]))?(.+)/ or return $name;
    my ($kind, $rest, @known, @parts) = ($1, $2);

    while ($rest !~ /\A\@/) # which ends the name
    {
        if ($rest =~ s/\A([0-9])// && $1 < @known) { push @parts, $known[$1]; next; } # one of those before, again
        elsif ($rest =~ s/\A\?A0x[0-9a-f]+\@//i) { push @known, '(anonymous namespace)'; }
        elsif ($rest =~ s/\A([a-z_]\w*)\@//i) { push @known, $1; }
        else { return $name; }

        push @parts, $known[-1];
    }

    @parts or return $name;
    unshift @parts, $kind == 0 ? $parts[0] : "~$parts[0]" if defined $kind; # a constructor or a destructor
    return join ('::', reverse @parts);
}

# --- What the list says of a place: the function that it is in, and how far; nothing before the first one. ---
sub nameOf
{
    my ($place, $isCall) = @_;
    my $inside = $isCall ? $place - 1 : $place; # a call goes back to what comes after it, which can be another function's
    my ($low, $high) = (0, scalar @starts);

    while ($low < $high) # the first that begins after it
    {
        my $middle = int (($low + $high) / 2);
        if ($starts[$middle] <= $inside) { $low = $middle + 1; } else { $high = $middle; }
    }

    return '' if $low == 0;

    my $start = $starts[$low - 1];
    my %seen;
    my @all = grep { ! $seen{$_}++ } @{$names{$start}};
    my $name = length $all[0] > $longestName ? substr ($all[0], 0, $longestName) . '...' : $all[0];
    my $others = @all - 1; # which the linker made one function, as they have the same code
    return sprintf ('%s + 0x%x%s', $name, $place - $start, $others == 0 ? '' : " (or one of $others others with the same code)");
}

# --- The report ---
my @lines;

if (defined $reportPath)
{
    open (my $file, '<', $reportPath) or stop ("$reportPath can't be read: $!");
    @lines = <$file>;
    close $file;
}
else
{
    @lines = <STDIN>;
}

s/\r?\n?\z// for @lines;

my ($version) = grep { /\A\s*Version: / } @lines;
defined $version or stop ("this is no crash report of Phazite's: it has no line that begins with \"Version:\".");
my ($build) = $version =~ /\(([0-9a-f]+)\)\s*\z/;
defined $build or stop ('the report says no build, so nothing can name its places.');
$build eq $mark or stop ("the report is of build $build and the list of build $mark: take the list from the release that the report's version names.");

my $places = 0;

for (@lines)
{
    if (/\A\s*(\S.*?)\+0x([0-9a-f]+)\s*\z/)
    {
        my ($file, $place) = ($1, hex $2);
        my $name = $file =~ /\A\Q$program\E(\.exe)?\z/ ? nameOf ($place, $places > 0) : '';
        $_ = sprintf ('%-28s  %s', $_, $name) if $name ne '';
        ++$places;
    }
    elsif (/\A\s*\(in no file\)\s*\z/)
    {
        ++$places;
    }

    print "$_\n";
}
