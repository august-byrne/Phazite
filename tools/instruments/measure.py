#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Makes Phazite's own instruments (resources/instruments) from recordings of real ones: README.md says how to run it.

A note that is struck or plucked is taken apart into its partials, each at a pitch that stays and at a level that falls in a
way of its own, and what is left beside them. Kept are each partial's pitch and its level at a few times, close together as
the note starts and far apart as it rings, with where in its turn it starts, and the level of what is left in bands of
frequency. That is all a file holds (src/song/devices/MeasuredInstrumentFile.h); the sampler makes the notes of it again
(src/devices/sampler/MeasuredInstrument.h). A note that is bowed or blown is measured by held.py.
"""
import argparse, html, io, json, os, re, sys, tarfile, time, urllib.error, urllib.parse, urllib.request, zipfile
from concurrent.futures import ThreadPoolExecutor
from math import gcd

import numpy as np
import soundfile
from scipy.signal import butter, fftconvolve, resample_poly, sosfiltfilt
from scipy.signal.windows import blackmanharris

import held

RATE = 48000
HERE = os.path.dirname(os.path.abspath(__file__))
STEP = 2.0                                                          # decibels from one letter to the next
LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"    # a level's: A the note's highest
STEPS = {"C": 0, "Db": 1, "C#": 1, "D": 2, "Eb": 3, "D#": 3, "E": 4, "F": 5, "Gb": 6, "F#": 6, "G": 7, "Ab": 8, "G#": 8, "A": 9, "Bb": 10, "A#": 10, "B": 11}
NOISE_BANDS = np.geomspace(60, 15000, 19)                           # hertz
HISS = RATE // 4                                                    # samples kept from before a note, which hold its recording's hiss
NOISE_TIMES = np.r_[np.arange(0, 0.02, 0.0015), np.geomspace(0.021, 2.2, 17)]    # seconds


# ------------------------------------------------------------------------------------------------------------ the recordings

def to_midi(name):
    note = re.fullmatch(r"([A-G][b#]?)(-?\d)", name.capitalize())
    return 12 * (int(note[2]) + 1) + STEPS[note[1]]


def download(url):
    for attempt in range(4):
        try:
            return urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "instrument-measuring"}), timeout=180).read()
        except OSError as error:
            problem = error
    raise problem


class Web(io.RawIOBase):
    """A file on the web that is read where it is, a few megabytes at a time: an archive of gigabytes, of which a few files are
    wanted."""
    PIECE = 1 << 22

    def __init__(self, url):
        self.url, self.real, self.at, self.first, self.held = url, None, 0, 0, b""
        self.size = int(self.ask(0, 0)[1].rsplit("/", 1)[1])

    def ask(self, first, last):
        for attempt in range(5):
            try:
                request = urllib.request.Request(self.real or self.url, headers={"User-Agent": "instrument-measuring", "Range": f"bytes={first}-{last}"})
                answer = urllib.request.urlopen(request, timeout=180)
                self.real = answer.geturl()                          # where the address led, which some hosts change after a while
                return answer.read(), answer.headers["Content-Range"]
            except OSError as error:
                problem, self.real = error, None
                time.sleep(2 * attempt)
        raise problem

    def readable(self):
        return True

    def seekable(self):
        return True

    def tell(self):
        return self.at

    def seek(self, offset, whence=0):
        self.at = offset + (0, self.at, self.size)[whence]
        return self.at

    def readinto(self, buffer):
        if not self.first <= self.at < self.first + len(self.held):
            if self.at >= self.size:
                return 0
            self.held, self.first = self.ask(self.at, min(self.size, self.at + max(self.PIECE, len(buffer))) - 1)[0], self.at
        part = self.held[self.at - self.first:][:len(buffer)]
        buffer[:len(part)] = part
        self.at += len(part)
        return len(part)


def decode(data, channel=None):
    """A recording's channels at 48 kHz, the louder one first, or the one asked for alone."""
    audio, rate = soundfile.read(io.BytesIO(data), dtype="float64", always_2d=True)
    if channel is not None:
        audio = audio[:, [channel]]
    audio = audio[:, np.argsort(-(audio ** 2).sum(axis=0), kind="stable")]
    audio = audio - audio.mean(axis=0)
    if rate != RATE:
        by = gcd(rate, RATE)
        audio = resample_poly(audio, RATE // by, rate // by, axis=0)
    return audio


def cut(audio, lowest):
    """The notes of a recording of several, each from its start to silence or to the next one's start, the room's rumble under
    the lowest of them taken out."""
    hop = RATE // 100
    level = lambda x: 20 * np.log10(np.abs(x[:len(x) // hop * hop]).reshape(-1, hop).max(axis=1) + 1e-9)
    whole = level(audio)
    audio = sosfiltfilt(butter(4, 0.75 * 440 * 2 ** ((lowest - 69) / 12), "highpass", fs=RATE, output="sos"), audio)
    clean = level(audio)
    def begins(i, after=0):                                          # 24 dB louder than in the quarter of a second before it
        return clean[i] > clean.max() - 26 and (i < 10 or clean[max(after, i - 25):i].min(initial=0) < clean[i] - 24)
    notes, i = [], 0
    while i < len(clean):
        if not begins(i):
            i += 1
            continue
        end = i + 20
        while end < len(whole) and whole[end] > -70 and not begins(end, i + 5):
            end += 1
        notes.append(audio[max(0, i * hop - HISS):(end - 2) * hop])
        i = end
    return notes


def onset_of(audio):
    """Where a note begins: a millisecond before it first passes a twentieth of its peak, looked for only from 35 ms before it
    is within 12 dB of its loudest. A soft note's recording can hold a sound as loud as that well before the note: a key going
    down, a chair."""
    hop = RATE // 200
    hops = audio[:len(audio) // hop * hop].reshape(-1, hop)
    power = np.convolve(np.mean(hops ** 2, axis=1), np.ones(4) / 4)[:len(hops)]     # over the 20 ms up to each hop's end
    near = int(np.argmax(power > power.max() / 16))
    first = max(0, near - 7) * hop
    return max(0, first + int(np.argmax(np.abs(audio[first:]) > 0.05 * np.abs(audio).max())) - 48)


def pitch_of(audio, lowest=36, highest=96):
    """A note's pitch by its autocorrelation, as a MIDI note with its fraction: between two notes, as it can't tell a pitch
    from its octaves below."""
    start = onset_of(audio) + 2400
    part = audio[start:start + 24000]
    part = np.pad(part, (0, max(0, 24000 - len(part))))
    correlation = np.fft.irfft(np.abs(np.fft.rfft(part * np.hanning(len(part)), 1 << 16)) ** 2)
    first, last = (int(RATE / (440 * 2 ** ((note - 69) / 12))) for note in (highest, lowest))
    k = first + int(np.argmax(correlation[first:last] * (1 - 0.0002 * np.arange(last - first))))
    a, b, c = correlation[k - 1:k + 2]
    between = (a - c) / (2 * (a - 2 * b + c)) if a - 2 * b + c < 0 else 0.0
    return 69 + 12 * np.log2(RATE / (k + between) / 440.0)


def recordings_of(source, folder, wants):
    """A source's recordings whose names its pattern takes and that hold a key it wants, each with what the pattern found in
    its name. Downloaded once: the pages' recordings one by one, or an archive, read in memory and never unpacked; of a zip,
    the files wanted alone, unless a copy of it lies beside the instruments' folders."""
    def kept(url, get=download):
        path = os.path.join(folder, urllib.parse.unquote(url.rsplit("/", 1)[-1]))
        if not os.path.exists(path):
            data = get(url)
            with open(path + ".part", "wb") as file:
                file.write(data)
            os.replace(path + ".part", path)
        with open(path, "rb") as file:
            return file.read()

    if "archive" in source:
        with tarfile.open(fileobj=io.BytesIO(kept(source["archive"]))) as archive:
            for member in sorted(archive.getmembers(), key=lambda member: member.name):
                if member.isfile() and (match := re.search(source["pattern"], member.name)) and wants(match):
                    yield match, decode(archive.extractfile(member).read(), source.get("channel"))
        return

    if "zip" in source:
        named = urllib.parse.unquote(urllib.parse.urlsplit(source["zip"]).path)
        here = os.path.join(os.path.dirname(folder), named.rsplit("/", 1)[-1])
        with zipfile.ZipFile(here if os.path.exists(here) else Web(source["zip"])) as archive:
            names = sorted(archive.namelist(), key=lambda name: archive.getinfo(name).header_offset)
            if "inside" in source:                                   # an archive in it, with one instrument's
                inside = next(name for name in names if name.rsplit("/", 1)[-1] == source["inside"])
                archive, names = zipfile.ZipFile(io.BytesIO(kept(inside, archive.read))), None
            for name in names or sorted(archive.namelist()):
                if (match := re.search(source["pattern"], name)) and wants(match):
                    yield match, decode(archive.read(name) if names is None else kept(name, archive.read), source.get("channel"))
        return

    page = source["page"]
    listing = kept(page).decode("utf-8", "replace")
    links = {urllib.parse.urljoin(page, urllib.parse.quote(urllib.parse.unquote(html.unescape(link)))) for link in re.findall(r'href="([^"]+\.aiff?)"', listing, flags=re.I)}
    wanted = [(link, match) for link in sorted(links) if (match := re.search(source["pattern"], urllib.parse.unquote(link))) and wants(match)]
    with ThreadPoolExecutor(6) as pool:                              # downloaded side by side, then read one at a time
        list(pool.map(lambda entry: kept(entry[0]) and None, wanted))
    for link, match in wanted:
        yield match, decode(kept(link), source.get("channel"))


def zone_centres(recipe):
    """The keys a recipe asks for a note near: every so many from its lowest to its highest."""
    return list(range(recipe["low"] + 1, recipe["high"] + 1, recipe["every"]))


def fetch(recipe, folder):
    """The notes a recipe may measure: {(dynamic, key): (audio, the pitch it has)}, each no longer than it is measured, with
    what its recording has of the quarter of a second before it."""
    os.makedirs(folder, exist_ok=True)
    found = {}
    centres, near = zone_centres(recipe), recipe.get("near", 1)
    is_near = lambda key: any(abs(key - centre) <= near for centre in centres)
    longest = int((recipe["seconds"] + 1.5) * RATE)
    for source in recipe["recordings"]:
        first, last = source.get("keys", [0, 127])
        takes = lambda key: first <= key <= last and is_near(key) and key in source.get("only", [key])
        called = lambda name: to_midi(name) + 12 * source.get("octaves", 0)

        def wants(match):
            parts = match.groupdict()
            if parts.get("dynamic") and source.get("as") and parts["dynamic"] not in source["as"]:
                return False
            if not parts.get("note"):
                return True
            low = called(parts["note"])
            return any(takes(key) for key in range(low, (called(parts["last"]) if parts.get("last") else low) + 1))

        for match, channels in recordings_of(source, folder, wants):
            parts = match.groupdict()
            audio = channels[:, 0]                                   # two microphones added would cancel some partials
            if parts.get("last"):                                    # several notes, a scale from one to the other
                low, high = called(parts["note"]), called(parts["last"])
                pieces = [note for note in cut(audio, low) if len(note) > RATE // 4]
                pitches = [pitch_of(note, low - 2, high + 2) for note in pieces]
                keys = range(low, high + 1)                          # all there, in order
                if len(pieces) != len(keys):
                    print(f"  {match[0]}: {len(pieces)} notes where its name says {len(keys)}, so each is called by its pitch")
                    keys = [round(pitch) for pitch in pitches]
                notes = [(key, pitch if abs(pitch - key) < 1 else float(key), note) for key, pitch, note in zip(keys, pitches, pieces) if low <= key <= high]
            elif parts.get("note"):
                notes = [(called(parts["note"]), float(called(parts["note"])), channels if "held" in recipe else audio)]
            else:                                                    # a name that doesn't say
                pitch = pitch_of(audio)
                notes = [(round(pitch), pitch, audio)]
            for key, pitch, note in notes:
                if takes(key):
                    dynamic = source.get("as", {}).get(parts.get("dynamic"), parts.get("dynamic")) or "ff"
                    start = max(0, onset_of(note if note.ndim == 1 else note[:, 0]) - HISS)
                    found.setdefault((dynamic, key), {})[parts.get("string") or ""] = (note[start:start + longest].astype(np.float32), pitch)
    # Of the strings a note can be played on, the one with the lowest fret, as a hand low on the neck takes it.
    strings = recipe.get("strings")
    if not strings:
        return {key: next(iter(notes.values())) for key, notes in found.items()}
    fret = lambda key, string: (key - strings[string]) if key - strings[string] <= 12 else 100 + key - strings[string]
    return {(dynamic, key): notes[min(notes, key=lambda string: fret(key, string))] for (dynamic, key), notes in found.items()}


# ------------------------------------------------------------------------------------------------------------- the measuring

def times_until(end, first=0.003, ratio=1.27):
    """When the partials' levels are kept: 3 ms after the start, then each step 1.27 times as long as the last."""
    times, step = [0.0], first
    while times[-1] < end:
        times.append(times[-1] + step)
        step *= ratio
    return np.array(times)


def fine_pitch(audio, pitch):
    """A pitch in hertz made exact to a cent, by how fast the fundamental turns against the guess."""
    seconds = np.arange(len(audio)) / RATE
    for first, last in ((0.05, 0.3), (0.1, 0.6)):
        length = int(max(0.04, 4 / pitch) * RATE)
        starts = np.linspace(first, last, 12)
        turned = []
        for start in (starts * RATE).astype(int):
            part = slice(start, start + length)
            turned.append(np.mean(audio[part] * np.exp(-2j * np.pi * pitch * seconds[part]) * np.hanning(length)))
        off = np.polyfit(starts, np.unwrap(np.angle(turned)), 1)[0] / (2 * np.pi)
        if abs(off) < 0.02 * pitch:
            pitch += off
    return pitch


def string_lines(audio, pitch, most, top, follow=False):
    """A string's partials: multiples of its pitch, a little stretched by its stiffness, each at its own exact place. Where a
    string has many (a harpsichord's hundred), each is followed from those before it, which say how stiff the string is ever
    more exactly: the first few alone leave the fiftieth in the wrong place."""
    size = 1 << 18
    part = audio[int(0.02 * RATE):int(0.62 * RATE)]
    spectrum = np.abs(np.fft.rfft(part * np.hanning(len(part)), size))
    hertz = np.fft.rfftfreq(size, 1 / RATE)
    stretch = []
    for k in range(2, 16):
        if k * pitch * 1.03 > top:
            break
        near = np.where((hertz > k * pitch * 0.992) & (hertz < k * pitch * 1.03))[0]
        best = near[np.argmax(spectrum[near])]
        if spectrum[best] > 12 * np.median(spectrum[(hertz > (k - 0.5) * pitch) & (hertz < (k + 0.5) * pitch)]):
            stretch.append((k, (hertz[best] / (k * pitch)) ** 2 - 1))
    stiffness = float(np.clip(np.median([over / k ** 2 for k, over in stretch]), 0, 0.0012)) if stretch else 0.0
    lines = []
    for k in range(1, most + 1):
        if follow and stretch:
            numbers, over = np.array(stretch).T                      # the higher ones say more
            stiffness = max(0.0, float(np.sum(over * numbers ** 2) / np.sum(numbers ** 4)))
        about = k * pitch * np.sqrt(1 + stiffness * k * k)
        if about > top:
            break
        near = np.where(np.abs(hertz - about) < min(max(1.5, 0.006 * about), 0.35 * pitch))[0]    # and not into the next one's place
        best = near[np.argmax(spectrum[near])]
        clear = spectrum[best] > 6 * np.median(spectrum[np.abs(hertz - about) < 0.5 * pitch])
        lines.append(float(hertz[best]) if clear else float(about))
        if follow and clear and k > 15:
            stretch.append((k, (lines[-1] / (k * pitch)) ** 2 - 1))
    return np.array(lines)


def bar_lines(audio, pitch, most, top, floor):
    """A struck bar's partials, which are no multiples: the strongest peaks of its first quarter of a second. The window has
    no side lobes, which would pass for partials beside a strong one."""
    size = 1 << 18
    part = audio[int(0.002 * RATE):int(0.252 * RATE)]
    spectrum = np.abs(np.fft.rfft(part * blackmanharris(len(part)), size))
    hertz = np.fft.rfftfreq(size, 1 / RATE)
    peaks = 1 + np.where((spectrum[1:-1] > spectrum[:-2]) & (spectrum[1:-1] >= spectrum[2:]))[0]
    peaks = peaks[(hertz[peaks] > 0.45 * pitch) & (hertz[peaks] < top) & (spectrum[peaks] > spectrum.max() * 10 ** (floor / 20))]
    lines = []
    for peak in sorted(peaks, key=lambda peak: -spectrum[peak]):
        if len(lines) < most and all(abs(hertz[peak] - line) > max(25.0, 0.02 * line) for line in lines):
            lines.append(float(hertz[peak]))
    return np.array(sorted(lines))


def levels_at(audio, lines, length, times):
    """The partials' power around each time, in decibels, each partial through a window so long. As the note starts, only the
    part of the window that is in the note counts."""
    half = length // 2
    window = np.hanning(length + 2)[1:-1]
    window /= window.sum()
    padded = np.pad(audio, half)
    at = np.minimum((times * RATE).astype(int), len(audio) - 1)
    wide = np.r_[0, np.diff(at)] // 4
    places = np.array([np.linspace(max(0, i - k), i + k, 9).astype(int) for i, k in zip(at, wide)])   # nine samples around each time
    seen = np.where(places < half, np.cumsum(window)[np.minimum(half + places, length - 1)], 1.0)
    waves = window[:, None] * np.exp(-2j * np.pi * np.arange(length)[:, None] * np.asarray(lines)[None, :] / RATE)
    parts = np.lib.stride_tricks.sliding_window_view(padded, length)[np.minimum(places.ravel(), len(audio) - 1)]
    level = 2 * np.abs(parts @ waves).reshape(len(times), 9, len(lines)) / seen[:, :, None]
    return 10 * np.log10(np.mean(level ** 2, axis=1).T + 1e-14)


def phases_of(audio, lines, length):
    """Where in its turn each partial starts, from 0 to 1, read back from where it rings clearly. A low note's partials meet once
    in each swing of the string, which the ear hears; at phases of their own making its pluck would blur."""
    start = int(0.03 * RATE)
    part = audio[start:start + 2 * length]
    turned = np.exp(-2j * np.pi * np.asarray(lines)[None, :] * np.arange(start, start + len(part))[:, None] / RATE)
    return np.angle((np.hanning(len(part)) * part) @ turned) / (2 * np.pi) % 1


def without(audio, lines, length):
    """A note without its partials, each taken out as wide as its window reads it."""
    half = length // 2
    window = np.hanning(length + 2)[1:-1]
    turns = np.cos(2 * np.pi * np.arange(-half, half + 1)[:, None] * np.asarray(lines)[None, :] / RATE)
    return audio - fftconvolve(audio, 2 * window / window.sum() * turns.sum(axis=1), "same")


def noise_levels(rest, length):
    """What is left beside the partials: its power in each band around each time, in decibels."""
    rows = []
    around = np.pad(rest, RATE // 2)                                 # silence, or a note's start would ring in the lowest bands
    for low, high in zip(NOISE_BANDS[:-1], NOISE_BANDS[1:]):
        band = sosfiltfilt(butter(2, [low, high], "bandpass", fs=RATE, output="sos"), around, padlen=0)[RATE // 2:][:len(rest)]
        power = np.concatenate([[0], np.cumsum(band ** 2)])
        row = []
        for i, time in enumerate(NOISE_TIMES):
            start = 0 if i == 0 else (NOISE_TIMES[i - 1] + time) / 2
            end = (time + NOISE_TIMES[i + 1]) / 2 if i + 1 < len(NOISE_TIMES) else length / RATE
            first = min(len(rest) - 9, int(start * RATE))
            last = max(first + 8, min(len(rest), int(end * RATE)))
            row.append(10 * np.log10((power[last] - power[first]) / (last - first) + 1e-14))
        rows.append(row)
    return np.array(rows)


def clean(rows, hiss, times, slowest):
    """Each row without its recording's hiss, whose power is taken off it; from where the hiss covers it, it goes on down at
    the slope it had. One that never rises 3 dB over the hiss is nothing but hiss."""
    out = np.full(rows.shape, -140.0)
    for row, floor, kept in zip(rows, hiss, out):
        clear = np.where(row > floor + 3)[0]
        if not len(clear):
            continue
        last = clear[-1]
        kept[:last + 1] = 10 * np.log10(np.maximum(10 ** (row[:last + 1] / 10) - 10 ** (floor / 10), 0.1 * 10 ** (row[:last + 1] / 10)))
        if last < len(row) - 1:
            first = max(0, last - 4)
            slope = min(slowest, (kept[last] - kept[first]) / (times[last] - times[first] + 1e-9))
            kept[last + 1:] = kept[last] + slope * (times[last + 1:] - times[last])
    return out


def fade(rows, times, quiet=-62.0):
    """Each row gone soon after it falls under what is heard beside the rest: a faint tail would only make a note longer."""
    for row in rows:
        heard = np.where(row > quiet)[0]
        last = heard[-1] if len(heard) else 0
        row[last + 1:] = np.minimum(row[last + 1:], row[last] - 40 * (times[last + 1:] - times[last]))
    return rows


def measure(audio, pitch, times, recipe):
    """One note's numbers, its levels over its own loudness: all of it together from 8 to 120 ms, as a piano's highest notes
    are more of the hammer's knock than of the string; or 8 dB under its start, for a bar too short to hold that long."""
    audio = np.asarray(audio, dtype=np.float64)
    start = onset_of(audio)
    before = audio[:max(0, start - RATE // 50)]                      # its recording's hiss, if it holds any
    audio = audio[start:]
    length = int((times[-1] + 0.05) * RATE)
    audio = np.pad(audio[:length], (0, max(0, length - len(audio))))
    hertz = 440 * 2 ** ((pitch - 69) / 12)
    most, top = recipe.get("partials", 32), recipe.get("top", 14500.0)
    if recipe["kind"] == "plucked":
        hertz = fine_pitch(audio, hertz)
        lines = string_lines(audio, hertz, most, top, recipe.get("follow", False))
        wides = [int(round(2 * RATE / hertz)) | 1] * len(lines)      # its zeros fall on the neighbours
        rows, phases, rest = levels_at(audio, lines, wides[0], times), phases_of(audio, lines, wides[0]), without(audio, lines, wides[0])
        # Its pitch as it is heard, by its lower partials together: a plucked string's are a little sharp of its fundamental.
        lower = slice(0, min(6, len(lines)))
        weights = 10 ** (rows[lower, 6] / 20)
        hertz = np.exp(np.average(np.log(lines[lower] / np.arange(1, len(lines) + 1)[lower]), weights=weights))
    else:
        lines = bar_lines(audio, hertz, most, top, recipe.get("floor", -62.0))
        spectrum = np.array([np.abs(np.dot(audio[:RATE // 4], np.exp(-2j * np.pi * line * np.arange(RATE // 4) / RATE))) for line in lines])
        away = np.abs(np.log2(lines / hertz)) * 12                   # its fundamental, wherever its maker tuned it: the strongest near
        hertz = lines[np.argmax(np.where(away < 1, spectrum, 0))] if away.min() < 1 else lines[np.argmin(away)]
        rows, phases, wides, rest = np.zeros((len(lines), len(times))), np.zeros(len(lines)), [0] * len(lines), audio
        for i in np.argsort(-spectrum):                              # the strongest first, each from what the ones before it left
            near = min([abs(lines[i] - other) for other in lines if other != lines[i]] + [lines[i]])
            wides[i] = int(np.clip(2 / near, max(0.0025, 2 / lines[i]), max(0.02, 2 / lines[i])) * RATE) | 1
            rows[i], phases[i] = levels_at(rest, [lines[i]], wides[i], times)[0], phases_of(rest, [lines[i]], wides[i])[0]
            rest = without(rest, [lines[i]], wides[i])
    noise = noise_levels(rest, length)
    if len(before) > RATE // 20:
        middle = np.array([len(before) / 2 / RATE])
        hiss = np.array([np.mean([levels_at(before, [line], min(wide, len(before) // 2) | 1, middle * (0.5 + 0.25 * k))[0, 0] for k in range(5)]) for line, wide in zip(lines, wides)])
        under = 10 * np.log10([np.mean(sosfiltfilt(butter(2, [low, high], "bandpass", fs=RATE, output="sos"), before) ** 2) + 1e-14
                               for low, high in zip(NOISE_BANDS[:-1], NOISE_BANDS[1:])])
    else:                                                            # a recording cut to its note, and cleaned by whoever cut it
        hiss, under = rows[:, -3:].min(axis=1) - 6, noise[:, -3:].min(axis=1) - 6
    rows, noise = clean(rows, hiss, times, -4.0), clean(noise, under, NOISE_TIMES, -20.0)
    early = lambda kept, at: np.mean(np.sum(10 ** (kept[:, (at > 0.008) & (at < 0.12)] / 10), axis=0))
    loudness = 10 * np.log10(early(rows, times) + early(noise, NOISE_TIMES))
    loudness = max(loudness, 10 * np.log10(np.sum(10 ** (rows / 10), axis=0).max()) - 8)
    # At its true pitch: a note a few cents off its key keeps its partials' ratios to what it plays.
    return dict(ratios=lines / hertz, phases=phases, levels=fade(rows - loudness, times), noise=fade(noise - loudness, NOISE_TIMES))


def typical(tables, near, ring):
    """Of a few neighbours, the one nearest the middle of all the notes around them: played across several keys, a note
    plucked duller or harder than the others would speak for all of them. Or nearest those that ring more (over 0.5) or less."""
    def heard(table):
        rows = np.full((24, table["levels"].shape[1]), -60.0)
        count = min(len(rows), len(table["levels"]))
        rows[:count] = np.maximum(table["levels"][:count], -60.0)
        return np.concatenate([rows.ravel(), np.maximum(table["noise"], -60.0).ravel()])
    middle = np.quantile([heard(table) for table in tables.values()], ring, axis=0)
    return min(near, key=lambda key: np.mean(np.abs(heard(tables[key]) - middle)))


# ----------------------------------------------------------------------------------------------------------------- the file

def write_levels(row, top):
    return "".join(LETTERS[int(np.clip(round((top - level) / STEP), 0, len(LETTERS) - 1))] for level in row)


def make(recipe, folder):
    notes = fetch(recipe, folder)
    is_held = "held" in recipe
    times, noise_times = (held.TIMES, held.NOISE_TIMES) if is_held else (times_until(recipe["seconds"]), NOISE_TIMES)
    to_hertz = lambda pitch: 440 * 2 ** ((pitch - 69) / 12)
    numbers = lambda audio, pitch: held.measure(np.float64(audio), to_hertz(pitch), recipe, NOISE_BANDS) if is_held else measure(audio, pitch, times, recipe)
    layers = []
    for layer in recipe["layers"]:
        dynamic = layer["dynamic"]
        tables = {key: numbers(*notes[dynamic, key]) for key in sorted(key for level, key in notes if level == dynamic)}
        zones = []
        for centre in zone_centres(recipe):
            near = [key for key in tables if abs(key - centre) <= recipe.get("near", 1)] or [min(tables, key=lambda key: abs(key - centre))]
            key = typical({key: table for key, table in tables.items() if abs(key - centre) <= 3 or key in near}, near, recipe.get("ring", 0.5))
            if not zones or key > zones[-1]["key"]:
                table = tables[key]
                top = float(np.ceil(max(table["levels"].max(), table["noise"].max())))
                zones.append(dict(key=key, level=top,
                                  partials=[f"{ratio:.4f} {phase:.2f} {write_levels(row, top)}".replace(".0000", "" if is_held else ".0000")
                                            for ratio, phase, row in zip(table["ratios"], table["phases"], table["levels"]) if row.max() > top - 66],
                                  noise=[write_levels(row, top) for row in table["noise"]]))
                if is_held and table["slide"].any():
                    zones[-1]["slide"] = [round(float(cents)) for cents in table["slide"]]
        layers.append(dict(velocities=layer["velocities"], notes=zones))
        print(f"  {layer['dynamic']}: {len(zones)} notes, {zones[0]['key']} to {zones[-1]['key']}", flush=True)
    to_ms = lambda seconds: [round(1000 * float(each), 1) for each in seconds]
    still = dict(players=1, detune=0.0, vibratoRate=5.5, vibratoDepth=0.0, shimmer=0.0, drift=0.0, sway=0.0, width=0.0)
    return dict(name=recipe["name"], source=recipe["source"], release=recipe["release"], spread=recipe.get("spread", 0.0),
                **(dict(held=still | recipe["held"]) if is_held else {}), times=to_ms(times),
                noiseBands=[round(float(edge)) for edge in NOISE_BANDS], noiseTimes=to_ms(noise_times), layers=layers)


def save(instrument, path):
    """One line for each partial, so that a change of one shows as that."""
    def lines(items, pad):
        return "[\n" + ",\n".join(pad + "  " + json.dumps(item) for item in items) + "\n" + pad + "]"
    text = "{\n"
    for name in ("name", "source", "release", "spread", "held", "times", "noiseBands", "noiseTimes"):
        if name in instrument:
            text += f'  "{name}": {json.dumps(instrument[name])},\n'
    text += '  "layers": [\n'
    layers = []
    for layer in instrument["layers"]:
        notes = [f'        {{\n          "key": {note["key"]},\n          "level": {json.dumps(note["level"])},\n'
                 + (f'          "slide": {json.dumps(note["slide"])},\n' if "slide" in note else "")
                 + f'          "partials": {lines(note["partials"], "          ")},\n          "noise": {lines(note["noise"], "          ")}\n        }}' for note in layer["notes"]]
        layers.append(f'    {{\n      "velocities": {json.dumps(layer["velocities"])},\n      "notes": [\n' + ",\n".join(notes) + "\n      ]\n    }")
    text += ",\n".join(layers) + "\n  ]\n}\n"
    assert json.loads(text) == json.loads(json.dumps(instrument))
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)
    return len(text)


def main():
    parser = argparse.ArgumentParser(description="Makes Phazite's own instruments from recordings of real ones (README.md).")
    parser.add_argument("recordings", help="a folder outside the repository for the recordings, which are downloaded once")
    parser.add_argument("instruments", nargs="*", help="the instruments to make, by name (all of recipes.json without any)")
    parser.add_argument("--to", default=os.path.join(HERE, "..", "..", "resources", "instruments"), help="where the files go")
    options = parser.parse_args()
    with open(os.path.join(HERE, "recipes.json"), encoding="utf-8") as file:
        recipes = json.load(file)["instruments"]
    unknown = set(options.instruments) - {recipe["name"] for recipe in recipes}
    if unknown:
        sys.exit(f"No recipe for {', '.join(sorted(unknown))}.")
    os.makedirs(options.to, exist_ok=True)
    for recipe in recipes:
        if not options.instruments or recipe["name"] in options.instruments:
            print(recipe["name"], flush=True)
            path = os.path.join(options.to, recipe["name"] + ".phaziteinstrument")
            print(f"  {save(make(recipe, os.path.join(options.recordings, recipe['name'])), path) / 1000:.0f} kB", flush=True)


if __name__ == "__main__":
    main()
