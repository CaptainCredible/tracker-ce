# Insert FX ideas – Tracker Mini firmware

Wishlist for new insert effects. Insert types are append-only (`insertfx::Type` in
core/libs/Audio/fx/insertFx.h), 16 params per slot, per-slot state must stay trivial (SDRAM boot trap).
Each slot owns a 2×1024-float delay line (`e.delay`) for scratch state.

Already in the firmware: EQ 3, PEQ 4, Comp, Limiter, Glue Comp, FET Comp, Overdrive,
Digiclip, Bit Crush, Tape, Tube, Brick, Console, Flanger, Phaser, Chorus, Soft Clip, Saturator, Diode,
Exciter, Reverb, Cassette, Asplode, Tape Stop, Grey, Filter, Comb, Asplode2, TwinBand, SC Send,
NoiseRect, Disperser, Gater (1.1.48b), Shifter, Speek (1.1.51b), Smear, WaveFilter (1.1.53b). On ice: Vocoder (1.1.45b; not working well, hidden since 1.1.50b).

## Wishlist
- [x] **Pitch + formant shifter** (1.1.51b: Shifter; PITCH, FINE, FORMANT, LOCK, SLOPPY, MIX) (Steinberg Voice Designer style): two sliders, pitch and formant,
  lockable or independent. PSOLA-based; glitchy mis-tracking is a feature (maybe add a "sloppiness"
  control).
- [x] **LPC speech-chip effect** (1.1.51b, Speek since 1.1.52b; EXCITE TRACK/BUZZ/NOISE, TUNE, RATE, BITS, ORDER, SR, TONE) (Sonic Charge Bitspeak style): frame-based LPC analysis, resynthesise
  with buzz/noise, crunch from low frame rate and coarse coefficient quantisation.
- [x] **Trance gate / auto gate** (1.1.48b, Gater since 1.1.50b: 12 preset patterns and a CUSTOM one set step by step with STEP and ON/OFF; per-step levels would need an editor page, so ACCENT lifts the on-beat steps instead): 16-step tempo-synced pattern, attack/release ramps, depth, optional
  per-step levels, swing, stereo patterns.
- [x] **Noise Rect** (1.1.48b) (port of my old SynthEdit VST): negative half passes through; positive half replaced
  by |white noise| × input. Add a DC blocker after it, maybe a threshold/mix control.
- [x] **Spectral blur / MP3 smear** (1.1.53b: Smear; QUALITY, SMEAR, DIFFUSE, LOW, HIGH, MIX; 4 at most) (FFT): per-bin magnitude smoothing over time, magnitude
  quantisation, top-N bins, band grouping. One "quality" knob from hi-fi to smudged. Band-limit range
  like Ableton Spectral Blur.
- [x] **Disperser** (1.1.48b, up to 96 stages since 1.1.51b) (Kilohearts Disperser style): chain of 2nd-order all-pass biquads; stages, centre
  frequency, spread/Q. Zero latency.
- [x] **Wavetable filter** (1.1.53b: WaveFilter, the zero-latency peak bank; built-in tables SAW, PWM, VOWEL, SYNC, ODDEVEN, COMB) (Kilohearts Filter Table style): wavetable frame harmonics become filter
  shape; scan to morph. Latency concern: consider a zero-latency resonant peak-filter bank instead of FFT.

## To check
- [x] Diode distortion DC offset: the curve is `asinh(in·g)/g`, an odd function, so a sine averages to
  zero and it adds no DC. (Saturator and Exciter, which are asymmetric, already have a DC blocker.)
  A DC-offset input still passes through; a DC blocker would only matter for that.

## Notes
- FFT effects (spectral blur, wavetable filter) could share one FFT engine; limit them to a few slots
  because of latency, memory and CPU.
