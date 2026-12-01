#!/usr/bin/env python3
"""
Composes the Snes9x RX menu music: a calm, loopable ambient piece.

Soft pads on Cmaj9 - Am9 - Fmaj9 - G6/9 at 72 BPM, a sine bass and a sparse
FM-bell melody, with a stereo delay and a light reverb. The reverb/delay tail
is folded into the start, so the loop has no seam.

    python tools/compose_menu_music.py out.wav
    oggenc -q 2 -o source/sounds/bg_music.ogg out.wav

Output: 32 kHz, 16-bit stereo WAV (the format of the original track).
"""
import sys
import wave
import numpy as np
from scipy.signal import lfilter

SR = 32000
BPM = 72
BEAT = 60.0 / BPM
BAR = 4 * BEAT
BARS = 16
LENGTH = BARS * BAR            # ~53.3 s
TAIL = 6.0                     # rendered past the end, folded into the start
N = int((LENGTH + TAIL) * SR)
LOOP = int(LENGTH * SR)
rng = np.random.default_rng(1985)


def freq(note):
    """MIDI note number to Hz."""
    return 440.0 * 2 ** ((note - 69) / 12.0)


def env_adsr(n, a, d, s, r, hold):
    """Envelope in samples: attack, decay, sustain level, release, hold length."""
    e = np.zeros(n)
    a, d, r, hold = int(a * SR), int(d * SR), int(r * SR), int(hold * SR)
    i = 0
    seg = min(a, n - i); e[i:i + seg] = np.linspace(0, 1, a, endpoint=False)[:seg]; i += seg
    seg = min(d, n - i); e[i:i + seg] = np.linspace(1, s, d, endpoint=False)[:seg]; i += seg
    seg = min(max(hold - a - d, 0), n - i); e[i:i + seg] = s; i += seg
    seg = min(r, n - i); e[i:i + seg] = np.linspace(s, 0, r)[:seg]
    return e


def add(buf, start, sig):
    s = int(start * SR)
    if s >= len(buf):
        return
    end = min(len(buf), s + len(sig))
    buf[s:end] += sig[:end - s]


def pad_voice(note, dur):
    """Soft pad: three detuned voices with gentle harmonics and slow attack."""
    n = int((dur + 2.5) * SR)
    t = np.arange(n) / SR
    out = np.zeros(n)
    for det in (-6, 0, 6):  # cents
        f = freq(note) * 2 ** (det / 1200.0)
        ph = rng.uniform(0, 2 * np.pi)
        # slow vibrato of about +-1 cent, as a phase offset of fixed depth
        vib = np.sin(2 * np.pi * 0.21 * t + ph)
        for h, amp in ((1, 1.0), (2, 0.28), (3, 0.10), (4, 0.04)):
            depth = f * h * 0.0006 / 0.21
            out += amp * np.sin(2 * np.pi * f * h * t + depth * vib + ph * h)
    out /= 3
    return out * env_adsr(n, 1.6, 0.8, 0.8, 2.4, dur)


def bass_note(note, dur):
    n = int((dur + 1.0) * SR)
    t = np.arange(n) / SR
    sig = np.sin(2 * np.pi * freq(note) * t) + 0.15 * np.sin(2 * np.pi * 2 * freq(note) * t)
    return sig * env_adsr(n, 0.04, 0.6, 0.55, 0.9, dur)


def bell(note, dur=2.4):
    """FM bell: a sine carrier modulated at 2x, index decaying with time."""
    n = int(dur * SR)
    t = np.arange(n) / SR
    f = freq(note)
    index = 2.2 * np.exp(-t / 0.35)
    sig = np.sin(2 * np.pi * f * t + index * np.sin(2 * np.pi * 2.0 * f * t))
    sig += 0.25 * np.sin(2 * np.pi * 3.0 * f * t) * np.exp(-t / 0.25)
    return sig * np.exp(-t / 0.9) * np.minimum(1, t / 0.004)


def comb(x, delay_s, g):
    d = int(delay_s * SR)
    a = np.zeros(d + 1); a[0] = 1; a[d] = -g
    return lfilter([1.0], a, x)


def allpass(x, delay_s, g):
    d = int(delay_s * SR)
    b = np.zeros(d + 1); b[0] = -g; b[d] = 1
    a = np.zeros(d + 1); a[0] = 1; a[d] = -g
    return lfilter(b, a, x)


def reverb(x, seed_offset=0.0):
    """Schroeder reverb: four combs in parallel, two allpasses in series."""
    y = sum(comb(x, dt + seed_offset, 0.80) for dt in (0.0297, 0.0371, 0.0411, 0.0437)) / 4
    y = allpass(y, 0.0050, 0.7)
    y = allpass(y, 0.0017, 0.7)
    return y


def lowpass(x, cutoff):
    a = np.exp(-2 * np.pi * cutoff / SR)
    return lfilter([1 - a], [1, -a], x)


# --- the piece ---------------------------------------------------------------
# chords: (bass root, pad notes), two bars each
C, Am, F, G = (36, [60, 64, 67, 71, 74]), (33, [57, 60, 64, 67, 71]), \
              (29, [53, 57, 60, 64, 67]), (31, [55, 59, 62, 64, 69])
progression = [C, Am, F, G] * 2

pads = np.zeros(N)
bass = np.zeros(N)
for i, (root, notes) in enumerate(progression):
    start = i * 2 * BAR
    for k, note in enumerate(notes):
        add(pads, start + 0.03 * k, pad_voice(note, 2 * BAR) * (0.16 if k else 0.20))
    for b in range(2):
        add(bass, start + b * BAR, bass_note(root, 1.6 * BEAT) * 0.34)
        add(bass, start + b * BAR + 2 * BEAT, bass_note(root + 7, 1.2 * BEAT) * 0.20)

# melody on a C major pentatonic, sparse; the second half answers the first
penta = [72, 74, 76, 79, 81, 84]
phrase_a = [(0, 76), (1.5, 79), (3, 81), (6, 79), (7, 76), (9.5, 74), (12, 72), (14, 74)]
phrase_b = [(0, 79), (1, 81), (2, 84), (5, 81), (7, 79), (9, 76), (11.5, 74), (13, 76), (15, 72)]
bells = np.zeros(N)
for half, phrase in enumerate((phrase_a, phrase_b)):
    for bar_off in (0, 8):
        if half == 1 and bar_off == 0:
            continue
        base = (bar_off if half == 0 else 8) * BAR
        for beat, note in phrase:
            add(bells, base + beat * BEAT * 2, bell(note) * 0.22)
# a few soft high sparkles
for k in range(10):
    tpos = rng.uniform(0, LENGTH - 2)
    add(bells, tpos, bell(rng.choice(penta) + 12, 1.6) * 0.05)

# --- mix ----------------------------------------------------------------------
pads = lowpass(pads, 2600)
dry = pads + bass + bells
wetL = reverb(pads * 0.6 + bells, 0.0)
wetR = reverb(pads * 0.6 + bells, 0.0013)

# stereo delay on the bells (dotted eighth)
d = int(0.75 * BEAT * SR)
echoL = np.zeros(N); echoR = np.zeros(N)
echoL[d:] = bells[:-d] * 0.30
echoR[2 * d:] = bells[:-2 * d] * 0.18

left = dry * 0.95 + wetL * 0.35 + echoL + 0.04 * np.roll(pads, 120)
right = dry * 0.95 + wetR * 0.35 + echoR + 0.04 * np.roll(pads, -120)
stereo = np.stack([left, right], axis=1)

# fold the tail into the start: seamless loop
loop = stereo[:LOOP].copy()
tail = stereo[LOOP:]
loop[:len(tail)] += tail

# gentle limiting and normalisation to -3 dBFS
loop = np.tanh(loop * 1.1) / np.tanh(1.1)
loop *= 0.708 / np.max(np.abs(loop))

pcm = (loop * 32767).astype("<i2")
out = sys.argv[1] if len(sys.argv) > 1 else "menu_music.wav"
with wave.open(out, "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(SR)
    w.writeframes(pcm.tobytes())
print("wrote %s: %.1f s, %d Hz stereo" % (out, LENGTH, SR))
