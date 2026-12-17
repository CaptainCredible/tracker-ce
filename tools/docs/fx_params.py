#!/usr/bin/env python3
"""Writes the insert-effect parameter reference into docs/CE-CC-manual.html.

Ranges and defaults come from the firmware's own table (insertfx::kDescs in insertFx.cpp), shown
the way the Mini shows them (masterInserts.cpp formatValue). What each parameter does is written
here, from the effect code. Run it again after changing an effect: it rewrites the block between
the FXPARAMS markers in the manual.

    python3 tools/docs/fx_params.py
"""
import json, math, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, 'core/libs/Audio/fx/insertFx.cpp')
HTML = os.path.join(ROOT, 'docs/CE-CC-manual.html')
SKIP = {'Off', 'Vocoder'}  # Vocoder: on ice (CE_VOCODER 0)


def hz_of(v):
    return 20.0 * 1000.0 ** (v / 127.0)


def fmt_hz(hz):
    if hz >= 1000:
        return '%d.%dk' % (int(hz / 1000), int(hz / 100) % 10)
    return '%d Hz' % int(hz + 0.5)


def lfo_hz(v):
    return 0.05 * 2 ** (v / 127.0 * 8.6439)


def fmt_lfo(hz):
    return ('%.2f Hz' % hz) if hz < 10 else ('%.1f Hz' % hz)


def parse():
    src = open(SRC).read()
    names = {k: re.findall(r'"([^"]*)"', v)
             for k, v in re.findall(r'const char\* const (k\w+)\[\] = \{([^}]*)\}', src)}
    body = src[src.index('const Desc kDescs[kTypeCount] = {'):]
    body = body[:body.index('\n};')]
    out = []
    for m in re.finditer(r'\{\s*"([^"]+)",\s*"([^"]+)",\s*(\w+),\s*(\w+),\s*\{(.*?)\}\s*\}', body, re.S):
        name, ps = m.group(1), m.group(5)
        if name in SKIP:
            continue
        params = []
        for kind, args in re.findall(r'(pctMax|pct|num|hz|list|lfoRate)\(([^()]*)\)', ps):
            a = [x.strip() for x in args.split(',')]
            label = a[0].strip('"')
            if kind == 'pct':
                d = int(a[1])
                rng, dflt = '0–100%', '%d%%' % ((d * 100 + 63) // 127)
            elif kind == 'pctMax':
                hi, d = int(a[1]), int(a[2])
                rng, dflt = '0–%d%%' % ((hi * 100 + 63) // 127), '%d%%' % ((d * 100 + 63) // 127)
            elif kind == 'num':
                lo, hi, d = int(a[1]), int(a[2]), int(a[3])
                unit = (' ' + a[4].strip('"')) if len(a) > 4 else ''
                rng = '%d to %d%s' % (lo, hi, unit)
                dflt = 'OFF' if (label == 'DRY' and d <= -60) else '%d%s' % (d, unit)
            elif kind == 'hz':
                d = int(a[1])
                rng, dflt = '20 Hz–20k', fmt_hz(hz_of(d))
            elif kind == 'lfoRate':
                d = int(a[1])
                rng, dflt = '0.05–50 Hz', fmt_lfo(lfo_hz(d))
            else:  # list(label, hi, def, names)
                hi, d, lst = int(a[1]), int(a[2]), names[a[3]]
                vals = lst[:hi + 1]
                rng = ', '.join(vals) if len(vals) <= 7 else '%s … %s (%d)' % (vals[0], vals[-1], len(vals))
                dflt = vals[d]
            params.append([label, rng, dflt])
        out.append((name, params))
    return out


# What each parameter does. Keyed by effect, then by the label the Mini shows.
E = {
 'EQ 3': {
  'LF FRQ': 'Low shelf corner, 30 to 500 Hz.',
  'LF GAIN': 'Lifts or cuts everything below the low corner.',
  'MF FRQ': 'Centre of the middle bell, 150 Hz to 9 kHz.',
  'MF GAIN': 'Lifts or cuts around the middle centre.',
  'MF Q': 'Width of the middle bell: Q 0.3 (wide) to 7.8 (narrow).',
  'HF FRQ': 'High shelf corner, 1.5 to 16 kHz.',
  'HF GAIN': 'Lifts or cuts everything above the high corner.',
 },
 'PEQ 4': {
  'LF FRQ': 'Low shelf corner, 30 to 450 Hz.',
  'LF GAIN': 'Low shelf lift or cut.',
  'LF Q': 'Shelf slope: gentle at 0%, steep (with a small bump at the corner) at 100%.',
  'LM FRQ': 'Low-mid bell centre, 100 Hz to 3 kHz.',
  'LM GAIN': 'Low-mid lift or cut.',
  'LM Q': 'Low-mid width: Q 0.4 (wide) to 10 (narrow).',
  'HM FRQ': 'High-mid bell centre, 400 Hz to 10 kHz.',
  'HM GAIN': 'High-mid lift or cut.',
  'HM Q': 'High-mid width: Q 0.4 to 10.',
  'HF FRQ': 'High shelf corner, 2 to 18 kHz.',
  'HF GAIN': 'High shelf lift or cut.',
  'HF Q': 'Shelf slope, as LF Q.',
  'LOW CUT': 'High pass, 20 to 400 Hz. 0% is off.',
  'HIGH CUT': 'Low pass, 3 to 20 kHz. 100% is off.',
  'OUT': 'Output level after the EQ.',
 },
 'Comp': {
  'THRESH': 'Level where the compression starts.',
  'RATIO': '1:1 at 0% up to 20:1 at 100%. Most of the travel is in the gentle ratios; the default is about 4:1.',
  'ATTACK': 'How fast it clamps down: 0.1 to 100 ms. Slow lets the start of each hit through.',
  'RELEASE': 'How fast it lets go: 10 ms to 2 s.',
  'KNEE': 'Soft knee width: the compression fades in over this many dB around the threshold.',
  'MAKEUP': 'Gain added after the compression.',
  'MIX': 'Blend of compressed and dry (parallel compression below 100%).',
  'SIDECHN': 'OFF listens to the channel itself. SC1–SC3 listen to a sidechain bus (fed by SC Send) instead: ducking.',
 },
 'Limiter': {
  'CEILING': 'The level the output never goes above.',
  'RELEASE': 'How fast it recovers: 5 to 500 ms. The attack is instant.',
  'GAIN': 'Drive into the limiter: louder, with the peaks held at the ceiling.',
  'SIDECHN': 'OFF listens to the channel. SC1–SC3 limit on what a sidechain bus does.',
 },
 'Glue Comp': {
  'THRESH': 'Level where the compression starts. The knee is a fixed 6 dB.',
  'RATIO': '2:1, 4:1 or 10:1.',
  'ATTACK': 'Fixed steps, 0.1 to 30 ms.',
  'RELEASE': 'Fixed steps, 0.1 to 1.2 s, or AUTO: quick on short peaks, slow on long passages.',
  'MAKEUP': 'Gain added after the compression.',
  'MIX': 'Blend of compressed and dry.',
  'SIDECHN': 'OFF listens to the channel, SC1–SC3 to a sidechain bus. The detector has a 60 Hz high pass, so the kick doesn\'t pump it all on its own.',
 },
 'FET Comp': {
  'INPUT': 'Drives the signal into a fixed −20 dB threshold: 0 to +30 dB. More input, more compression.',
  'OUTPUT': 'Output level. The output is soft clipped, so pushing it adds grit.',
  'ATTACK': '1 to 7, slow to fast: 0.8 ms down to 0.02 ms. Higher is faster, as on the hardware it imitates.',
  'RELEASE': '1 to 7, slow to fast: 1.1 s down to 50 ms.',
  'RATIO': '4:1, 8:1, 12:1, 20:1, or ALL (all buttons in: a hard, squashed sound).',
  'SIDECHN': 'OFF listens to the channel, SC1–SC3 to a sidechain bus.',
 },
 'Gate': {
  'THRESH': 'The gate opens above this level and closes again 6 dB below it, so it doesn\'t chatter.',
  'RANGE': 'How far it closes. −80 dB is silence; −20 dB just turns the gaps down.',
  'ATTACK': 'How fast it opens: 0.05 to 50 ms.',
  'HOLD': 'How long it stays open after the sound drops: 0 to 500 ms.',
  'RELEASE': 'How fast it closes after the hold: 5 ms to 2 s.',
  'SIDECHN': 'OFF listens to the channel. SC1–SC3 open the gate from a sidechain bus: a gate keyed from a drum.',
 },
 'Overdrive': {
  'DRIVE': 'Gain into the clipper: 1× to 40×. The output is divided by the same gain, so on a loud sound more DRIVE is quieter (up to about 30 dB): bring LEVEL up.',
  'TONE': 'Low pass after the clipper, 900 Hz to 14 kHz.',
  'LEVEL': 'Output level.',
  'MIX': 'Blend of driven and dry.',
 },
 'Digiclip': {
  'DRIVE': 'Gain into the clipper: 1× to 40×. The output is divided by the same gain, so on a loud sound more DRIVE is quieter: bring LEVEL up.',
  'FOLD': 'From hard clipping (0%) to wavefolding (100%): the peaks fold back instead of flattening, for a brighter, buzzier sound.',
  'LEVEL': 'Output level.',
  'MIX': 'Blend of clipped and dry.',
 },
 'Bit Crush': {
  'BITS': 'Bit depth: 16 is clean, 1 is a square wave.',
  'RATE': 'Holds each sample for this many samples: 1 is the full 44.1 kHz, 4 about 11 kHz, 64 about 690 Hz (whole steps only). With CH set: semitones above the note (the screen shows NOTE, +12 st...): the sample rate is the note\'s, or a pitch above it, so the aliasing is in tune.',
  'MIX': 'Blend of crushed and dry.',
  'CH': 'OFF: RATE holds whole samples. 1–16: the sample rate follows the held note on that MIDI channel, any pitch, RATE setting the interval above it.',
  'GLIDE': 'With CH: the sample rate slides to a new note over this time: 0% jumps, then 5 ms up to 2 s.',
 },
 'Soft Clip': {
  'DRIVE': 'Gain into the clipper: 1× to 24×.',
  'KNEE': 'Where the rounding starts: late and hard at 0%, early and soft at 100%.',
  'TONE': 'Low pass after the clipper, 900 Hz to 14 kHz.',
  'LEVEL': 'Output level.',
 },
 'Diode': {
  'DRIVE': 'Gain into the diode curve: 1× to 20×.',
  'TONE': 'Low pass after the clipper, 900 Hz to 14 kHz.',
  'LEVEL': 'Output level.',
  'MIX': 'Blend of driven and dry.',
 },
 'Tape': {
  'AMOUNT': 'Saturation, plus a head bump at 90 Hz of up to 2.5 dB.',
  'TONE': 'The rolled-off top: a low pass from 3.5 to 18 kHz.',
  'LEVEL': 'Output level.',
 },
 'Tube': {
  'AMOUNT': 'Saturation.',
  'BIAS': 'Asymmetry: more bias, more even harmonics (warmer, thicker).',
  'LEVEL': 'Output level.',
 },
 'Brick': {
  'AMOUNT': 'Transformer saturation: the lows saturate first.',
  'TONE': 'Low pass, 2.5 to 16 kHz.',
  'LEVEL': 'Output level.',
 },
 'Console': {
  'AMOUNT': 'Gentle, slightly asymmetric clipping, like a mixing desk pushed hard.',
  'AIR': 'High shelf at 9 kHz, up to +5 dB.',
  'LEVEL': 'Output level.',
 },
 'Saturator': {
  'DRIVE': 'Gain into the saturation.',
  'BIAS': 'Asymmetry: even harmonics. The offset it makes is taken out again.',
  'TONE': 'Low pass, 900 Hz to 14 kHz.',
  'MIX': 'Blend of saturated and dry.',
 },
 'Exciter': {
  'FREQ': 'Only the sound above this (1.5 to 12 kHz) gets new harmonics.',
  'AMOUNT': 'Drive on that band: 1× to 12×.',
  'MIX': 'How much of the made harmonics is added.',
 },
 'Cassette': {
  'DRIVE': 'Tape saturation.',
  'WOW': 'Slow pitch drift.',
  'FLUTTER': 'Fast pitch wobble.',
  'HISS': 'Tape noise.',
  'DROPOUT': 'How often the level dips, as on worn tape.',
  'STEREO': 'How differently the two sides wobble.',
  'LOW CUT': 'Takes out the lows, as a small deck does.',
  'HI CUT': 'Takes out the highs.',
  'MIX': 'Blend of tape and dry.',
 },
 'Flanger': {
  'RATE': 'Sweep speed: 0.05 to 10 Hz.',
  'DEPTH': 'How far the delay sweeps.',
  'FEEDBK': 'Feedback, ±100 (±0.95). Negative gives a hollower sound.',
  'DELAY': 'The shortest delay: 0.12 to 0.8 ms. Sets where the sweep sits.',
  'MIX': 'Blend. At 100% the wet is half, the classic flange.',
 },
 'Phaser': {
  'RATE': 'Sweep speed.',
  'DEPTH': 'How far the notches sweep up from 200 Hz (up to 20×).',
  'FEEDBK': 'Feedback, ±100. More feedback, sharper notches.',
  'STAGES': 'All-pass stages: 4, 6 or 8. More stages, more notches.',
  'MIX': 'Blend of phased and dry.',
 },
 'Chorus': {
  'RATE': 'Wobble speed: 0.1 to 5 Hz.',
  'DEPTH': 'How far the voices drift.',
  'DELAY': 'Base delay of the voices: 4 to 14 ms.',
  'VOICES': '2, 3 or 4 delayed voices.',
  'SPREAD': 'How wide the voices go in stereo.',
  'TONE': 'Low pass on the voices, 1.5 to 18 kHz.',
  'MIX': 'Blend of the voices and dry.',
 },
 'Reverb': {
  'SIZE': 'Decay time.',
  'DAMP': 'How fast the highs die out in the tail.',
  'PREDLY': 'Gap before the reverb starts.',
  'DIFFUS': 'How smeared the early reflections are: low sounds like echoes, high like a wash.',
  'MIX': 'Blend of reverb and dry.',
  'HOLD': 'ON shuts the input out and lets the tail ring on, near forever. Up to 4 reverbs at once.',
 },
 'Filter': {
  'MODE': 'Low pass, high pass or band pass.',
  'SLOPE': '6, 12 or 24 dB per octave.',
  'FLAVOUR': 'CLEAN (a state variable filter), LADDER (fatter, the resonance thins the lows) or DIRTY (driven).',
  'CUTOFF': 'Cutoff frequency, 20 Hz to about 20 kHz. With CH set: semitones from the note (the screen shows NOTE, +7 st, −12 st...), so the filter tracks the keys.',
  'RESO': 'Resonance at the cutoff.',
  'DRIVE': 'Gain into the filter: 1× to 8×.',
  'MIX': 'Blend of filtered and dry.',
  'CH': 'OFF: CUTOFF is in Hz. 1–16: the cutoff follows the held note on that MIDI channel, CUTOFF setting the interval from it (until the first note, it is in Hz).',
  'GLIDE': 'With CH: the cutoff slides to a new note over this time: 0% jumps, then 5 ms up to 2 s.',
 },
 'Comb': {
  'TYPE': 'COMB+ rings at all harmonics of FREQ. COMB− rings at odd harmonics only, an octave lower, more hollow.',
  'FREQ': 'Pitch of the ringing, 45 Hz to 5 kHz.',
  'FEEDBK': 'How long it rings (up to 0.97).',
  'DAMP': 'Low pass inside the loop, from 20 kHz down to 800 Hz: the ringing goes dull.',
  'MIX': 'Blend of comb and dry.',
  'CH': 'OFF uses FREQ. 1–16 follows the held note on that MIDI channel instead (sequencer MIDI out or MIDI in).',
  'GLIDE': 'With CH: portamento. A new note slides from the last one over this time: 0% jumps, then 5 ms up to 2 s.',
  'POLY': 'With CH: how many held notes ring at once, 1 to 8, each a comb of its own: the track rings at the chord. A let-go note rings out; with none held the last chord stays. Up to 4 Combs can be polyphonic at once (more play one note).',
  'FEEDBK+': 'Raises the top of FEEDBK from 0.97 toward 0.9995: the ringing goes on for seconds and, near the top, sings by itself. A soft clip inside the loop holds it in. At 0% it is as before.',
 },
 'TwinBand': {
  'L HP MIN': 'Left high pass: lowest point of its sweep.',
  'L HP MAX': 'Left high pass: highest point of its sweep.',
  'L LP MIN': 'Left low pass: lowest point of its sweep.',
  'L LP MAX': 'Left low pass: highest point of its sweep.',
  'R HP MIN': 'Right high pass: lowest point.',
  'R HP MAX': 'Right high pass: highest point.',
  'R LP MIN': 'Right low pass: lowest point.',
  'R LP MAX': 'Right low pass: highest point.',
  'L HP RATE': 'Speed of the left high pass LFO.',
  'L LP RATE': 'Speed of the left low pass LFO.',
  'R HP RATE': 'Speed of the right high pass LFO.',
  'R LP RATE': 'Speed of the right low pass LFO.',
  'SHAPE': 'LFO shape: SINE, TRI or RANDOM.',
  'PHASE': 'How far the right LFOs run ahead of the left.',
  'SLOPE': '12 or 24 dB per octave.',
  'MIX': 'Blend of filtered and dry.',
 },
 'SC Send': {
  'BUS': 'Which sidechain bus it feeds: SC1, SC2 or SC3.',
  'LEVEL': 'How much goes to the bus.',
  'DRY': 'What the channel passes on: 0 dB is all of it, OFF (−60) none, so the channel only feeds the bus.',
 },
 'NoiseRect': {
  'AMOUNT': 'How much noise takes the place of the wave.',
  'THRESH': 'Only the part of the wave above this (0 to half full scale) is turned to noise.',
  'TONE': 'Low pass on the noise, 400 Hz to 20 kHz.',
  'LEVEL': 'Output level.',
  'MIX': 'Blend of noise and dry.',
 },
 'Disperser': {
  'STAGES': 'How many all-pass stages: 1 to 96. More stages, a longer smear: a chirp or zap on drums.',
  'FREQ': 'Where the smear is centred.',
  'SPREAD': 'Spreads the stages over up to 6 octaves around FREQ.',
  'PINCH': 'Q of the stages, 0.5 to 8: higher focuses the smear on FREQ.',
  'MIX': 'Blend. Below 100% the phase shift combs against the dry.',
 },
 'Choppr': {
  'PATTERN': '12 preset step patterns, or CUSTOM, your own.',
  'RATE': 'Length of a step: 1/32 to 1/4 note, following the tempo.',
  'LENGTH': 'Steps in the pattern, 1 to 16.',
  'WIDTH': 'How long each step stays open, as a share of its STEP LEN: up to 400%. Above 100% a step holds on into the next ones, tying them.',
  'ATTACK': 'Fade in of each opening: 0.1 to 30 ms.',
  'RELEASE': 'Fade out: 1 to 300 ms.',
  'DEPTH': 'How far it closes. 100% is silence.',
  'ACCENT': 'Level of the steps between the beats. Every 4th step is always full.',
  'SWING': 'Delays every other step, up to 45%.',
  'R SHIFT': 'Offsets the right side by this many steps: a stereo pattern.',
  'STEP': 'Which step ON/OFF edits (CUSTOM).',
  'STEP LEN': 'The selected step: OFF, or how long it is open, 1/4, 1/2, 1 or 2 steps (2 ties it into the next). Editing switches PATTERN to CUSTOM.',
  'CH': 'OFF, or a MIDI channel: it is open only while a note is held there, and each new note starts the pattern from step 1. With PATTERN ALL it is a plain gate played by the notes.',
  },
 'Shifter': {
  'PITCH': 'Shift in semitones.',
  'FINE': 'Fine shift in cents.',
  'FORMANT': 'Moves the formants (the vowel colour) on their own: up for smaller, down for bigger.',
  'LOCK': 'ON: the formants move with the pitch, like speeding up a tape.',
  'SLOPPY': 'Lets the tracking slip a little, for a looser, more human doubling.',
  'MIX': 'Blend of shifted and dry. Use 50% for a harmony.',
  'TRACK': 'Pitch tracking: FAST (less delay) or BETTER (fewer glitches).',
  'CH': 'OFF, or a MIDI channel: hard-tune. The voice goes to the held note, whatever pitch it came in at, and PITCH counts semitones from the note (NOTE on it). It keeps the last note after it ends.',
  'GLIDE': 'With CH: a new note slides from the last one, 5 ms to 2 s. 0% jumps: the robotic step.',
  'POLY': 'With CH: how many held notes it sings at once, 1 to 3: hold a chord for harmonies, each a voice of its own.',
 },
 'Loopr': {
  'PLAY': 'ON starts a loop: it records from that moment until it has LENGTH and plays it from the start, over and over. OFF lets the sound through again. It is macro A, so a Macro 1 fx plays it from the pattern.',
  'LENGTH': 'How much it loops, at the song\'s tempo: 1/128 to 2 bars, with triplets (1/24, 1/12, 1/6, 1/3) and dotted (3/16, 3/8, 3/4), 4 s at most. Change it while it plays: shorter repeats the start of the loop, longer records on until it has it. NOTE: the loop is one period of the note held on CH, so it plays at that note: a tiny loop of the sound, played as an instrument (GLIDE slides between notes; PITCH and FINE still move it).',
  'PITCH': 'Plays the loop higher or lower, ±24 semitones.',
  'FINE': 'Fine pitch in cents. An LFO here bends it smoothly.',
  'GLIDE': 'Pitch changes slide over up to 2 s instead of jumping.',
  'MODE': 'TAPE: faster and higher together, like a tape; played faster than it records, it rolls on what it has (half, a quarter... of LENGTH), in time, until the rest is in. SHIFT: the loop keeps its length and only the pitch moves (grains). Its first time round comes 40 ms late (the grains need a moment); from the second it is in step.',
  'MIX': 'How much loop replaces the sound while it plays. At 100% only the loop is heard.',
  'CH': 'OFF, or a MIDI channel: a note held there plays the loop, as PLAY does, and sets its pitch, with PITCH on top: MIDI note 60 (C) plays it as recorded, 72 an octave up. Letting go stops it. With LENGTH NOTE the note sets the loop\'s length instead of its speed.',
  'RETRIG': 'With CH: ON starts the loop from the top at each new note.',
 },
 'Speek': {
  'EXCITE': 'What drives the voice: TRACK (the channel itself), BUZZ (a buzz at TUNE), NOISE (a whisper) or NOTE (a buzz at the MIDI note on CH).',
  'TUNE': 'Pitch of BUZZ and NOTE, ±24 semitones. BUZZ starts from 110 Hz.',
  'RATE': 'Frames per second, 10 to 200: low sounds blocky and robotic.',
  'BITS': 'Bits per frame value, 2 to 8: fewer, cruder.',
  'ORDER': 'Filter order, 4 to 16: higher keeps more of the vowel detail.',
  'SR': 'Sample rate of the chip: 7k, 11k or 22k.',
  'TONE': 'Low pass, 800 Hz to 16 kHz.',
  'LEVEL': 'Output level.',
  'MIX': 'Blend of chip and dry.',
  'CH': 'The MIDI channel NOTE follows.',
  'GLIDE': 'EXCITE NOTE: portamento. A new note slides from where its voice was over this time: 0% jumps, then 5 ms up to 2 s.',
  'POLY': 'EXCITE NOTE: how many held notes buzz at once, 1 to 8. Above 1, play chords and the voice sings them: a vocoder in the style of an old speech chip, with no carrier to set up. With more notes held than POLY, the newest play.',
 },
 'Smear': {
  'QUALITY': 'From hi-fi (100%) to smudged and lo-fi (0%).',
  'SMEAR': 'How slowly the levels of each band follow the sound: a blur in time.',
  'DIFFUSE': 'Scatters the phases: from clear to washy.',
  'LOW': 'Below this the sound passes untouched.',
  'HIGH': 'Above this the sound passes untouched.',
  'MIX': 'Blend of smeared and dry.',
  'HOLD': 'ON freezes the spectrum: the sound held as a drone. Up to 4 Smears at once.',
 },
 'Wilter': {
  'TABLE': 'The shape the peaks are set to: SAW, PWM, VOWEL, SYNC, ODDEVEN or COMB.',
  'SCAN': 'Moves through the table: the shape changes as it goes.',
  'FREQ': 'Base note of the peaks (the first harmonic).',
  'HARMS': 'How many peaks: 4 to 32.',
  'RESO': 'How sharp the peaks are: Q 2 to 80.',
  'STRETCH': 'Pulls the peaks off the harmonic series, ±50: inharmonic, bell-like.',
  'LEVEL': 'Output level.',
  'MIX': 'Blend of filtered and dry.',
  'CH': 'OFF uses FREQ. 1–16 follows the held note on that MIDI channel.',
  'GLIDE': 'With CH: portamento. The peaks slide to a new note over this time: 0% jumps, then 5 ms up to 2 s.',
  'POLY': 'With CH: how many held notes at once, 1 to 8. The 32 peaks are shared: each note gets HARMS of them, at most 32 ÷ POLY (4 notes: 8 each), so the CPU stays the same. A let-go note rings out; with none held the last chord stays.',
  'FEEDBK': 'Sends the output back into the input: each pass sharpens the peaks further than RESO goes, and near the top they ring on by themselves. The level comes down as it rises. At 0% it is as before.',
 },
 'Ring Mod': {
  'SOURCE': 'The carrier: a SINE, TRI or SQUARE at FREQ, or a sidechain bus SC1–SC3 (another channel as the carrier).',
  'FREQ': 'Carrier frequency, for the internal carriers. With CH set: semitones from the note (NOTE, +7 st, +12 st...): exact ratios, 1:1 at NOTE, 2:1 at +12 st.',
  'SPREAD': 'Right carrier up to half an octave higher: stereo movement. Internal carriers only.',
  'LEVEL': 'Output level.',
  'MIX': 'Blend of ring mod and dry.',
  'CH': 'OFF: FREQ is in Hz. 1–16: the internal carrier plays the held note on that MIDI channel, FREQ setting the interval from it, so the ring mod stays in tune. Not with a sidechain SOURCE.',
  'GLIDE': 'With CH: the carrier slides to a new note over this time: 0% jumps, then 5 ms up to 2 s.',
 },
 'Asplode': {
  'LEVEL': 'Peak of the envelope: how far the loop opens up.',
  'SPREAD': 'Makes the right loop longer than the left: wider.',
  'TIME': 'Attack of the envelope: fast at the top.',
  'START': 'Where the loop starts before it opens.',
  'XFADE': 'Crossfade at the loop point, 0 to 1000 samples: fewer clicks.',
  'PITCH': '−5 to +5 V, 1 V per octave. The top plays as recorded; below the middle it plays reversed.',
 },
 'Asplode2': {
  'LEVEL': 'Peak of the envelope: how far the loop opens up.',
  'SPREAD': 'Makes the right loop longer than the left.',
  'TIME': 'Attack of the envelope.',
  'LENGTH': 'Longest loop, up to 1 s.',
  'XFADE': 'Crossfade at the loop point.',
  'PITCH': '1 V per octave, as Asplode. Below the middle plays reversed.',
  'DRIFT': 'The loop start moves forward while held, up to real time.',
 },
 'Tape Stop': {
  'TIME': 'How long the stop takes: 50 ms to 3 s.',
  'CURVE': 'Low keeps speed, then drops at the end; high slows at once.',
  'SPIN-UP': 'Speed-up on release: 0 jumps straight back, otherwise 50 ms to 2 s.',
 },
 'Grey': {
  'AMOUNT': 'The knob: how far into the echo it is. The slow build comes from the punch-in envelope or a macro on AMOUNT.',
  'TIME': 'Ping-pong echo time, following the tempo.',
  'FEEDBK': 'Echo feedback (×0.92 at full amount).',
  'NARROW': 'Narrows the echoes: high pass up to 1 kHz, low pass down to 1.2 kHz.',
  'FADE': 'How far the dry drops at full amount.',
 },
}

# The audio examples (tools/audiosim/render.py renders them to docs/audio): the file, its dry
# source, and what is heard. Keep in step with render.cpp's examples.
LM = ' Level-matched to the dry sound: on the Mini more DRIVE is quieter, so bring LEVEL up.'
AUDIO = {
 'EQ 3': ('eq3', 'mix', 'The mix, MF GAIN +12 dB, a narrow Q, MF FRQ swept from 0 to 100%.'),
 'PEQ 4': ('peq4', 'mix', 'The mix, LOW CUT swept from off to 400 Hz.'),
 'Comp': ('comp', 'drums', 'Drums, THRESH −32 dB, a high ratio, a slow attack that lets the hits through, +12 dB makeup.'),
 'Limiter': ('limiter', 'mix', 'The mix, GAIN swept from 0 to +24 dB into a −1 dB ceiling.'),
 'Glue Comp': ('gluecomp', 'mix', 'The mix, THRESH −24 dB, 4:1, +8 dB makeup.'),
 'FET Comp': ('fetcomp', 'drums', 'Drums, INPUT pushed hard, RATIO ALL.'),
 'Gate': ('noisegate', 'hiss', 'A voice with hiss under it, THRESH −30 dB, RELEASE 28%: the hiss goes in the gaps.'),
 'Overdrive': ('overdrive', 'bass', 'Bass, DRIVE swept from 0 to 100%.' + LM),
 'Digiclip': ('digiclip', 'bass', 'Bass, DRIVE 70%, FOLD swept from clipping to folding.' + LM),
 'Bit Crush': ('bitcrush', 'mix', 'The mix at 6 bits, RATE swept from 1 to 32.'),
 'Soft Clip': ('softclip', 'mix', 'The mix, DRIVE swept from 0 to 100%.' + LM),
 'Diode': ('diode', 'bass', 'Bass, DRIVE swept from 0 to 100%.' + LM),
 'Tape': ('tape', 'mix', 'The mix, AMOUNT swept from 0 to 100%.'),
 'Tube': ('tube', 'chords', 'Chords, BIAS 71%, AMOUNT swept from 0 to 100%.'),
 'Brick': ('brick', 'bass', 'Bass, AMOUNT swept from 0 to 100%.'),
 'Console': ('console', 'mix', 'The mix, AIR 79%, AMOUNT swept from 0 to 100%.'),
 'Saturator': ('saturator', 'mix', 'The mix, DRIVE swept from 0 to 100%.'),
 'Exciter': ('exciter', 'drums', 'Drums, FREQ at its lowest, AMOUNT swept from 0 to 100%.'),
 'Cassette': ('cassette', 'mix', 'The mix, more wow, flutter and hiss than the defaults.'),
 'Flanger': ('flanger', 'mix', 'The mix, FEEDBK 70.'),
 'Phaser': ('phaser', 'chords', 'Chords, 8 stages, FEEDBK 60.'),
 'Chorus': ('chorus', 'chords', 'Chords, the defaults.'),
 'Reverb': ('reverb', 'drums', 'Drums, MIX 43%.'),
 'Filter': ('filter', 'mix', 'The mix through a 24 dB ladder low pass, RESO 71%, CUTOFF swept up.'),
 'Comb': ('combpoly', 'drums', 'Drums, CH 1, POLY 4: chords held on MIDI channel 1 (Am, F, C, G), FEEDBK 93%, DAMP 39%.'),
 'TwinBand': ('twinband', 'chords', 'Chords, the defaults: four LFOs sweeping the two sides.'),
 'SC Send': ('scsend', 'drumschords', 'Drums sent to SC1 and chords with a Comp listening to SC1: the chords duck under the drums.'),
 'NoiseRect': ('noiserect', 'drums', 'Drums, THRESH swept from 0 to 100%.'),
 'Disperser': ('disperser', 'drums', 'Drums, PINCH 71%, STAGES swept from 1 to 96.'),
 'Choppr': ('gater', 'chords', 'Chords, the TRANCE1 pattern at 120 BPM.'),
 'Shifter': ('shiftertune', 'voice', 'A voice, CH 1, TRACK BETTER: hard-tuned to a melody on MIDI channel 1, a note each half bar.'),
 'Loopr': ('loopr', 'drums', 'Drums, LENGTH 1/4: PLAY on at bar 2, beat 3 records the next beat and loops it; from bar 3, notes on MIDI channel 1 (CH 1, RETRIG ON) play it at C, C, G, C up, E♭, E♭, G down and C down, a beat each.'),
 'Speek': ('speekpoly', 'voice', 'A voice through the chip, EXCITE NOTE, POLY 4: chords held on MIDI channel 1 (Am, F, C, G), GLIDE 31%.'),
 'Smear': ('smear', 'chords', 'Chords, DIFFUSE 47%, SMEAR swept from 0 to 100%.'),
 'Wilter': ('wilterpoly', 'drums', 'Drums, CH 1, POLY 4, RESO 87%: chords held on MIDI channel 1 (Am, F, C, G).'),
 'Ring Mod': ('ringmod', 'voice', 'A voice, a sine carrier swept up from about 100 Hz to 2.6 kHz.'),
 'Asplode': ('asplode', 'drums', 'Drums, pressed on bar 2, beat 3 (it loops what it heard), released on bar 3, beat 3.'),
 'Asplode2': ('asplode2', 'drums', 'Drums, pressed on bar 2, beat 3, released on bar 3, beat 3.'),
 'Tape Stop': ('tapestop', 'mix', 'The mix, pressed on bar 2, beat 3 (it stops), released on bar 3, beat 3 (SPIN-UP 47%).'),
 'Grey': ('grey', 'mix', 'The mix as a punch-in, the envelope bringing AMOUNT up over about two seconds, released on bar 4.'),
}

NOTES = {
 'Loopr': 'Two in the project at once.',
 'Asplode': 'Loops the tail of what it heard before the press. One in the project.',
 'Asplode2': 'Records from the press. Shares Asplode\'s one place.',
 'Grey': 'One in the project.',
 'Tape Stop': 'Punch-in only.',
}


def main():
    data = {}
    missing = []
    for name, params in parse():
        rows = []
        for label, rng, dflt in params:
            if label.startswith('BITS ') and name == 'Choppr':
                continue  # hidden on the Mini: CUSTOM's storage
            text = E.get(name, {}).get(label)
            if text is None:
                missing.append('%s / %s' % (name, label))
                text = ''
            rows.append([label, rng, dflt, text])
        data[name] = {'p': rows}
        if name in NOTES:
            data[name]['n'] = NOTES[name]
        if name in AUDIO:
            data[name]['a'] = list(AUDIO[name])
    if missing:
        print('no explanation for:', ', '.join(missing), file=sys.stderr)
        return 1
    js = '  // FXPARAMS-BEGIN (written by tools/docs/fx_params.py from insertFx.cpp)\n  const fxParams = ' + \
         json.dumps(data, ensure_ascii=False, separators=(',', ':')) + ';\n  // FXPARAMS-END\n'
    html = open(HTML, encoding='utf-8').read()
    b, e = '  // FXPARAMS-BEGIN', '  // FXPARAMS-END\n'
    if b in html:
        i, j = html.index(b), html.index(e) + len(e)
        html = html[:i] + js + html[j:]
    else:
        k = html.index('  const fx = [')
        html = html[:k] + js + html[k:]
    open(HTML, 'w', encoding='utf-8').write(html)
    print('%d effects, %d parameters' % (len(data), sum(len(v['p']) for v in data.values())))
    return 0


if __name__ == '__main__':
    sys.exit(main())
