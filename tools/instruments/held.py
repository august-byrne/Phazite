# SPDX-License-Identifier: AGPL-3.0-or-later
"""Measures a note that is bowed or blown, for measure.py.

Such a note's partials are whole multiples of its pitch, locked together, and never still: its player's vibrato moves them, and
in a section every player's own pitch. So its levels as it holds are read as the power around each multiple, over some seconds,
and what lies between them is noise. Its start is what tells a trumpet from a clarinet, and is measured closely: how the pitch
slides in, and each harmonic's level and phase through a window two periods of the note long, turned with that slide.
"""
import numpy as np
from scipy.signal import butter, sosfiltfilt

RATE = 48000
TIMES = np.array([0, 0.008, 0.016, 0.026, 0.038, 0.052, 0.07, 0.095, 0.13, 0.18, 0.25, 0.35, 0.5, 0.7, 0.95])        # seconds
NOISE_TIMES = np.array([0, 0.006, 0.012, 0.02, 0.03, 0.045, 0.065, 0.1, 0.15, 0.22, 0.33, 0.5, 0.7, 0.95])
HOLDS_FROM, HOLDS_TO = 1.0, 4.5                                     # seconds: where it is read as it holds
SIZE = 1 << 18                                                      # of the long spectra
decibels = lambda power: 10 * np.log10(power + 1e-14)


def start_of(audio):
    """Where a held note begins: 5 ms before its level passes a twentieth of the one it holds, looked for from the quietest place
    in its first quarter of a second, before which another note may still ring."""
    level = np.sqrt(np.convolve(audio ** 2, np.ones(480) / 480, "same"))
    held = np.median(level[int(0.5 * RATE):int(3 * RATE)])
    quiet = int(np.argmin(level[:RATE // 4]))
    return max(0, quiet + int(np.argmax(level[quiet:] > 0.05 * held)) - 240)


def spectrum_of(audio):
    """The power at each step of a long spectrum, all of them together the sound's."""
    window = np.hanning(len(audio))
    return np.abs(np.fft.rfft(audio * window, SIZE)) ** 2 * 2 / (SIZE * np.sum(window ** 2))


def pitch_of(audio, hertz):
    """A note's own frequency near its name's, within 80 cents: where most lies around its first ten harmonics."""
    middle = audio[int(0.6 * RATE):int(3.1 * RATE)] if len(audio) > 3 * RATE else audio[len(audio) // 5:-len(audio) // 5]
    sums = np.r_[0, np.cumsum(spectrum_of(middle))]
    best = (0.0, hertz)
    for cents in range(-80, 81, 2):
        pitch, total = hertz * 2 ** (cents / 1200), 0.0
        for k in range(1, 11):
            if k * pitch > 9000:
                break
            at, wide = k * pitch * SIZE / RATE, max(3, k * pitch * 0.004 * SIZE / RATE)
            total += np.sqrt(sums[int(at + wide)] - sums[int(at - wide)])
        best = max(best, (total, pitch))
    return best[1]


def hold_of(audio, pitch, count, edges):
    """What it holds: each harmonic's level, and the noise's in each band, in decibels."""
    power = spectrum_of(audio[int(HOLDS_FROM * RATE):min(len(audio) - RATE // 2, int(HOLDS_TO * RATE))])
    sums, step = np.r_[0, np.cumsum(power)], RATE / SIZE
    harmonics, between = [], np.ones(len(power), bool)
    for k in range(1, int(20000 / pitch)):
        wide = min(0.48 * pitch, max(5.0, 0.035 * k * pitch))        # as far as a vibrato takes it, and not into its neighbours
        first, last = int((k * pitch - wide) / step), int((k * pitch + wide) / step) + 1
        between[first:last] = False
        if k <= count:
            reach = int(0.48 * pitch / step)
            middle = int(k * pitch / step)
            near = np.r_[power[max(0, middle - reach):first], power[last:middle + reach]]
            floor = 1.4 * np.median(near) if len(near) > 8 else 0.0    # noise's median is less than its mean
            harmonics.append(max(1e-14, sums[last] - sums[first] - floor * (last - first)))
    noise, at = [], np.arange(len(power)) * step
    for low, high in zip(edges[:-1], edges[1:]):
        band = (at >= low) & (at < high)
        heard = band & between
        # Its mean from its median, which harmonics that stray out of their places lift little; none where they fill the band.
        noise.append(np.median(power[heard]) / np.log(2) * np.sum(band) if np.sum(heard) > 20 else 1e-14)
    return decibels(2 * np.array(harmonics)), decibels(np.array(noise))


def window_of(pitch):
    """How long a window reads a note's start: two of its periods, in which its other harmonics cancel, or 8 ms."""
    return int(max(2.05 / pitch, 0.008) * RATE) | 1


def turned(audio, phase, at, length):
    """What is heard of a wave of that phase around a sample, through a window so long: its amplitude and its own phase."""
    window = np.hanning(length + 2)[1:-1]
    places = np.arange(at - length // 2, at - length // 2 + length)
    inside = (places >= 0) & (places < len(audio))
    places = places[inside]
    return 2 * np.sum(audio[places] * np.exp(-1j * phase[places]) * window[inside]) / np.sum(window)


def slide_of(audio, before, pitch, count, length):
    """How far the pitch is from where it settles at each of TIMES, in cents: by how fast the strongest harmonic turns. At most
    20 cents, and gone by 0.2 s: more than that is misread, as a note's first moments are, and would play out of tune."""
    grid = np.arange(0, RATE, 120)
    turn = 2 * np.pi * pitch * np.arange(len(audio)) / RATE
    levels = [np.mean([abs(turned(audio, k * turn, before + at, length)) for at in grid[::4]]) for k in range(1, min(count, 6) + 1)]
    strongest = 1 + int(np.argmax(levels))
    heard = np.array([turned(audio, strongest * turn, before + at, length) for at in grid])
    speed = np.gradient(np.unwrap(np.angle(heard))) * RATE / 120 / (2 * np.pi * strongest * pitch)
    cents = 1200 * np.log2(np.maximum(0.5, 1 + speed))
    clear = np.flatnonzero(np.abs(heard) > 0.2 * np.abs(heard).max())    # from where it is loud enough to say
    cents = np.interp(np.arange(len(cents)), clear, cents[clear])
    cents = np.convolve(np.pad(cents, 4, "edge"), np.ones(9) / 9, "valid")
    slide = np.interp(TIMES * RATE, grid, cents)
    slide = slide - np.interp(0.3, TIMES, slide) * np.minimum(1, TIMES / 0.3)
    most = np.interp(TIMES, [0.05, 0.2], [20, 0])
    return np.clip(slide, -most, most)


def noise_of(rest, before, held, edges):
    """What is left beside the harmonics as a note starts, in each band: and what it holds from 0.18 s on, near which no more
    is believed, as harmonics that move leave some of themselves behind."""
    rows = []
    most = held[:, None] + np.interp(NOISE_TIMES, [0.05, 0.1, 0.18], [25, 10, 3])
    for low, high in zip(edges[:-1], edges[1:]):
        band = sosfiltfilt(butter(2, [low, high], "bandpass", fs=RATE, output="sos"), np.pad(rest, RATE // 4))[RATE // 4:][:len(rest)]
        power = np.r_[0, np.cumsum(band ** 2)]
        row = []
        for i, time in enumerate(NOISE_TIMES):
            start = before + int((NOISE_TIMES[i - 1] + time) / 2 * RATE) if i else before
            end = before + int((time + NOISE_TIMES[i + 1]) / 2 * RATE) if i + 1 < len(NOISE_TIMES) else before + int(1.2 * RATE)
            end = min(len(rest), max(end, start + int(RATE / (high - low))))
            row.append(decibels((power[end] - power[start]) / max(1, end - start)))
        rows.append(row)
    rows = np.array(rows)
    late = NOISE_TIMES > 0.05
    rows[:, late] = np.minimum(rows[:, late], most[:, late])
    rows[:, NOISE_TIMES > 0.18] = held[:, None]
    return rows


def heard_by(audio, start, pitch, slide, count, edges):
    """What one microphone hears of a note: its harmonics' levels at each of TIMES and their phases, and the noise's levels, in
    decibels."""
    levels, noise = hold_of(audio[start:], pitch, count, edges)
    before = min(start, RATE // 10)
    part = audio[start - before:start + int(1.6 * RATE)]
    length = window_of(pitch)
    seconds = np.arange(len(part)) / RATE - before / RATE
    phase = 2 * np.pi * pitch * np.cumsum(2 ** (np.interp(seconds, TIMES, slide) / 1200)) / RATE
    phase -= phase[before]
    rows, phases, rest = [], [], part.copy()
    for k in range(1, count + 1):
        heard = np.array([turned(part, k * phase, before + int(time * RATE), int(max(length, min(0.1, 0.3 * time) * RATE)) | 1) for time in TIMES])
        rows.append(decibels(np.abs(heard) ** 2))
        phases.append(np.angle(np.sum(heard[2:9] * np.abs(heard[2:9]))) / (2 * np.pi) % 1)
        wave = np.interp(seconds, TIMES, heard.real, left=0) + 1j * np.interp(seconds, TIMES, heard.imag, left=0)
        rest -= np.real(wave * np.exp(1j * k * phase))
    rows = np.minimum(rows, levels[:, None] + 12)                    # what a moment adds to a harmonic isn't its own
    rows[:, -1] = levels
    rows[:, -2] = (rows[:, -2] + levels) / 2
    return rows, np.array(phases), noise_of(rest, before, noise, edges)


def evened(levels, rise):
    """A note's levels as it is played evenly: at most so many seconds until it is within 6 dB of what it holds, and never far over
    or under that later on. A player's note swells and sinks, and a section's can take half a second to come in, which would
    drag behind the beat. What each harmonic has of the whole at each time stays."""
    whole = decibels(np.sum(10 ** (levels / 10), axis=0))
    whole = whole - whole[-1]
    least = -6 * (rise / np.maximum(TIMES, 0.001)) ** 1.2
    most = 1 + 4 * np.exp(-TIMES / 0.15)
    return levels + np.clip(whole, least, most) - whole


def measure(channels, hertz, recipe, edges):
    """One note's numbers, as measure.py writes them, its levels over its loudness as it holds: the power its microphones hear
    of each, as each of them alone misses what the room takes from its place; and the phases the loudest hears."""
    channels = channels.reshape(len(channels), -1)
    loudest = channels[:, 0]
    pitch, start = pitch_of(loudest, hertz), start_of(loudest)
    count = min(recipe.get("partials", 64), int(recipe.get("top", 15000) / pitch))
    slide = np.zeros(len(TIMES))
    if recipe.get("slides", True):
        before = min(start, RATE // 10)
        slide = slide_of(loudest[start - before:start + int(1.6 * RATE)], before, pitch, count, window_of(pitch))
    heard = [heard_by(channel, start, pitch, slide, count, edges) for channel in channels.T]
    together = lambda which: decibels(np.mean([10 ** (one[which] / 10) for one in heard], axis=0))
    levels, noise = evened(together(0), recipe.get("rise", 0.045)), together(2)
    loudness = decibels(np.sum(10 ** (levels[:, -1] / 10)) + 2 * np.sum(10 ** (noise[:, -1] / 10)))
    return dict(ratios=np.arange(1, count + 1), phases=heard[0][1], levels=levels - loudness, noise=noise - loudness, slide=slide)
