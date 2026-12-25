#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Makes the drums and percussion that come with Phazite as measurements (resources/drums) from recordings of real ones:
README.md says how to run it.

A hit is taken apart into a skin's ringing modes, each with its level and its phase in time, as its pitch falls and it beats
against its neighbours, and what is left: noise whose level moves in each of 36 bands, and whose spectrum is kept finely, as a
cymbal is hundreds of narrow lines. What isn't in the middle is noise too, in 18 bands. That is all a file holds
(src/devices/drums/MeasuredHits.h), which makes the hits of it again.
"""
import argparse, io, json, os, re, sys, zipfile
from math import gcd

import numpy as np
import soundfile
from scipy.signal import butter, fftconvolve, lfilter, resample_poly, sosfiltfilt

from measure import HERE, LETTERS, RATE, STEP, download

BANDS = np.geomspace(40, 20000, 37)                                 # hertz
SIDE_BANDS = BANDS[::2]
SPECTRUM_STEP, SPECTRUM_TOP = 16, 18000                             # hertz
FLOOR = -60.0                                                       # decibels under a hit's loudest 10 ms: a level under it is silence
RUN_TWICE = 1.0                                                     # decibels: a band's filter, run both ways here, passes so much less than the one that makes it


def times_until(end, first=0.0007, ratio=1.22):
    """When levels are kept: 0.7 ms after the start, then each step 1.22 times as long as the last."""
    times, step = [0.0], first
    while times[-1] < end:
        times.append(times[-1] + step)
        step *= ratio
    return np.array(times)


TIMES = times_until(6.0)


# ------------------------------------------------------------------------------------------------------------ the recordings

def equalize(audio, kind, hertz, decibels=0.0, q=0.8):
    """A bell, a shelf or a cut, as an engineer sets one on a microphone (the cookbook's formulas)."""
    turn = 2 * np.pi * hertz / RATE
    cosine, alpha, gain = np.cos(turn), np.sin(turn) / (2 * q), 10 ** (decibels / 40)
    if kind == "bell":
        b, a = [1 + alpha * gain, -2 * cosine, 1 - alpha * gain], [1 + alpha / gain, -2 * cosine, 1 - alpha / gain]
    elif kind == "cut lows":
        b, a = [(1 + cosine) / 2, -(1 + cosine), (1 + cosine) / 2], [1 + alpha, -2 * cosine, 1 - alpha]
    elif kind == "lift highs":
        root = 2 * np.sqrt(gain) * alpha
        b = [gain * ((gain + 1) + (gain - 1) * cosine + root), -2 * gain * ((gain - 1) + (gain + 1) * cosine), gain * ((gain + 1) + (gain - 1) * cosine - root)]
        a = [(gain + 1) - (gain - 1) * cosine + root, 2 * ((gain - 1) - (gain + 1) * cosine), (gain + 1) - (gain - 1) * cosine - root]
    else:
        sys.exit(f"No equalizer called {kind}.")
    return lfilter(np.array(b) / a[0], np.array(a) / a[0], audio, axis=0)


def mix(archive, drum, name):
    """A hit as its microphones hear it together, each at its level, from its start to where it has died away."""
    out = None
    for microphone, decibels in drum["microphones"].items():
        with archive.open(microphone.replace("{hit}", name)) as file:
            audio, rate = soundfile.read(io.BytesIO(file.read()), dtype="float64", always_2d=True)
        if rate != RATE:
            audio = resample_poly(audio, RATE // gcd(rate, RATE), rate // gcd(rate, RATE), axis=0)
        audio = np.repeat(audio, 2, axis=1) if audio.shape[1] == 1 else audio[:, :2]
        audio = audio * 10 ** (decibels / 20)
        out = audio if out is None else out[:min(len(out), len(audio))] + audio[:min(len(out), len(audio))]
    for band in drum.get("equalizer", []):
        out = equalize(out, *band)
    loud = np.abs(out).max(axis=1)
    out = out[max(0, int(np.argmax(loud > 0.03 * loud.max())) - 24):]
    around = np.convolve(np.abs(out).max(axis=1), np.ones(960) / 960, "same")
    last = np.flatnonzero(around > 10 ** ((FLOOR - 2) / 20) * around.max())[-1] + RATE // 20
    out = out[:min(last, int(drum.get("seconds", 5.0) * RATE))].copy()
    fade = min(len(out) // 3, RATE // 5)
    out[-fade:] *= (0.5 + 0.5 * np.cos(np.linspace(0, np.pi, fade)))[:, None]
    return out


# ------------------------------------------------------------------------------------------------------------- the measuring

def wave(hertz, levels, turns, length):
    """A mode made again of its numbers, as the file says it."""
    t = np.arange(length) / RATE
    return np.sqrt(2) * 10 ** (np.interp(t, TIMES, levels) / 20) * np.cos(2 * np.pi * (hertz * t + np.interp(t, TIMES, turns)))


def modes_of(audio, most, floor=-40.0, apart=20.0):
    """The strongest ringing modes, 20 Hz apart or more, one after another out of what the ones before leave: (hertz, levels, turns); and the rest."""
    length, rest, found = len(audio), audio.copy(), []
    t = np.arange(length) / RATE
    part = slice(int(0.002 * RATE), int(0.4 * RATE))
    window = np.hanning(2 * len(audio[part]))[len(audio[part]):]
    frequencies = np.fft.rfftfreq(1 << 18, 1 / RATE)
    least = None
    for _ in range(most):
        spectrum = np.abs(np.fft.rfft(rest[part] * window, 1 << 18))
        spectrum[(frequencies < 30) | (frequencies > 14000)] = 0
        for hertz, _, _ in found:
            spectrum[np.abs(frequencies - hertz) < apart] = 0
        strongest = int(np.argmax(spectrum))
        least = least or spectrum[strongest] * 10 ** (floor / 20)
        if spectrum[strongest] < least:
            break
        hertz = frequencies[strongest]
        wide = int(max(0.012, 2.5 / hertz) * RATE) | 1
        view = np.hanning(wide + 2)[1:-1]
        view /= view.sum()
        turned = 2 * fftconvolve(rest * np.exp(-2j * np.pi * hertz * t), view, "same")
        turned /= np.minimum(1, np.cumsum(view)[np.minimum(wide // 2 + np.arange(length), wide - 1)])    # as it starts, only the part in it counts
        at = np.minimum((TIMES * RATE).astype(int), length - 1)
        levels = 20 * np.log10(np.abs(turned[at]) + 1e-7) - 10 * np.log10(2)
        levels[TIMES * RATE >= length] = -140
        turns = np.unwrap(np.angle(turned))[at] / (2 * np.pi)
        found.append((hertz, levels, turns))
        rest = rest - wave(hertz, levels, turns, length)
    return found, rest


def band_levels(audio, edges):
    """Its power in each band around each time, in decibels."""
    at = np.minimum((np.r_[0, (TIMES[1:] + TIMES[:-1]) / 2, TIMES[-1] + 1] * RATE).astype(int), len(audio))
    out = np.full((len(edges) - 1, len(TIMES)), -140.0)
    around = np.pad(audio, RATE // 2)                                # silence, or a hit's start would ring in the lowest bands
    for row, low, high in zip(out, edges[:-1], edges[1:]):
        band = sosfiltfilt(butter(2, [low, min(high, 23900)], "bandpass", fs=RATE, output="sos"), around, padlen=0)
        power = np.r_[0, np.cumsum(band[RATE // 2:][:len(audio)] ** 2)]
        for i in range(len(TIMES)):
            first, last = at[i], max(at[i] + 8, at[i + 1])
            if last <= len(audio):
                row[i] = 10 * np.log10((power[last] - power[first]) / (last - first) + 1e-14) + RUN_TWICE
    return out


def spectrum_of(audio):
    """What is left's own spectrum: its power at every step, once its start is over, in decibels under its highest."""
    seconds = min(1.6, len(audio) / RATE)
    part = audio[int((0.06 if seconds > 0.4 else 0.004) * RATE):int(seconds * RATE)]
    power = np.abs(np.fft.rfft(part * np.hanning(len(part)), 1 << 18)) ** 2
    cells = (np.fft.rfftfreq(1 << 18, 1 / RATE) / SPECTRUM_STEP).astype(int)
    count = SPECTRUM_TOP // SPECTRUM_STEP
    mean = np.bincount(cells, power)[:count] / np.maximum(1, np.bincount(cells))[:count]
    return 10 * np.log10(mean / mean.max() + 1e-12)


def write_levels(levels, top, floor=FLOOR):
    """A line's letters, up to where it is silent."""
    heard = np.flatnonzero(levels > floor)
    count = heard[-1] + 1 if len(heard) else 0
    return "".join(LETTERS[int(np.clip(round((top - level) / STEP), 0, len(LETTERS) - 1))] for level in levels[:count])


def measure(audio, modes):
    middle, side = audio.mean(axis=1), (audio[:, 0] - audio[:, 1]) / 2
    loudness = 10 * np.log10(np.convolve(middle ** 2, np.ones(RATE // 100) / (RATE // 100)).max())
    found, rest = modes_of(middle, modes)
    noise = np.minimum(band_levels(rest, BANDS), band_levels(middle, BANDS)) - loudness                  # no more than the hit has: what the modes missed isn't noise
    sides = band_levels(side, SIDE_BANDS) - loudness
    found = [(hertz, levels - loudness, turns) for hertz, levels, turns in found if (levels - loudness).max() > FLOOR]
    top = float(np.ceil(max([noise.max(), sides.max()] + [levels.max() for _, levels, _ in found])))
    lines = []
    for hertz, levels, turns in found:
        letters = write_levels(levels, top)
        # At the pitch it settles at, so that its phase moves only while it falls there.
        last = len(letters) - 1
        settled = (turns[last] - turns[last - 6]) / (TIMES[last] - TIMES[last - 6]) if last >= 8 else 0.0
        ahead = np.round(100 * (turns - settled * TIMES))[:len(letters)].astype(int)
        lines.append(f"{hertz + settled:.2f} {letters} {','.join(map(str, ahead - 100 * (ahead[0] // 100)))}")
    return dict(level=top, modes=lines, noise=[write_levels(row, top) for row in noise], side=[write_levels(row, top) for row in sides],
                spectrum=write_levels(spectrum_of(rest), 0.0, -200.0))


# ----------------------------------------------------------------------------------------------------------------- the file

def save(kit, path):
    """One line for each mode and band, so that a change of one shows as that."""
    pad = lambda depth: "  " * depth
    lines = lambda items, depth: "[" + ",".join("\n" + pad(depth + 1) + json.dumps(item) for item in items) + ("\n" + pad(depth) if items else "") + "]"
    drums = []
    for drum in kit["drums"]:
        hits = [f'{pad(4)}{{\n{pad(5)}"level": {json.dumps(hit["level"])},\n' + "".join(f'{pad(5)}"{name}": {lines(hit[name], 5)},\n' for name in ("modes", "noise", "side"))
                + f'{pad(5)}"spectrum": {json.dumps(hit["spectrum"])}\n{pad(4)}}}' for hit in drum["hits"]]
        drums.append(f'{pad(2)}{{\n{pad(3)}"name": {json.dumps(drum["name"])},\n{pad(3)}"hits": [\n' + ",\n".join(hits) + f"\n{pad(3)}]\n{pad(2)}}}")
    text = "{\n" + "".join(f'{pad(1)}"{name}": {json.dumps(kit[name])},\n' for name in ("name", "source", "times", "bands", "sideBands", "spectrumStep")) + f'{pad(1)}"drums": [\n' + ",\n".join(drums) + f"\n{pad(1)}]\n}}\n"
    assert json.loads(text) == json.loads(json.dumps(kit))
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)
    return len(text)


def main():
    parser = argparse.ArgumentParser(description="Makes Phazite's measured drums from recordings of real ones (README.md).")
    parser.add_argument("recordings", help="a folder outside the repository for the recordings, which are downloaded once")
    parser.add_argument("kits", nargs="*", help="the files to make, by name (all of drums.json without any)")
    parser.add_argument("--to", default=os.path.join(HERE, "..", "..", "resources", "drums"), help="where the files go")
    options = parser.parse_args()
    with open(os.path.join(HERE, "drums.json"), encoding="utf-8") as file:
        kits = json.load(file)["kits"]
    unknown = set(options.kits) - {kit["name"] for kit in kits}
    if unknown:
        sys.exit(f"No recipe for {', '.join(sorted(unknown))}.")
    os.makedirs(options.to, exist_ok=True)
    os.makedirs(options.recordings, exist_ok=True)
    for kit in kits:
        if options.kits and kit["name"] not in options.kits:
            continue
        path = os.path.join(options.recordings, re.sub(r"\W", "_", kit["archive"].rsplit("/", 1)[1]))
        if not os.path.exists(path):
            data = download(kit["archive"])
            with open(path + ".part", "wb") as file:
                file.write(data)
            os.replace(path + ".part", path)
        print(kit["name"], flush=True)
        made = dict(name=kit["name"], source=kit["source"], times=[round(1000 * float(time), 1) for time in TIMES], bands=[round(float(edge), 1) for edge in BANDS],
                    sideBands=[round(float(edge), 1) for edge in SIDE_BANDS], spectrumStep=SPECTRUM_STEP, drums=[])
        with zipfile.ZipFile(path) as archive:
            for drum in kit["drums"]:
                made["drums"].append(dict(name=drum["name"], hits=[measure(mix(archive, drum, name), drum.get("modes", 0)) for name in drum["hits"]]))
                print(f"  {drum['name']}: {len(drum['hits'])} hits", flush=True)
        print(f"  {save(made, os.path.join(options.to, kit['name'] + '.json')) / 1000:.0f} kB", flush=True)


if __name__ == "__main__":
    main()
