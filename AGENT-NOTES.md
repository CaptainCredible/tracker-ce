# Agent notes: CE-CC fork

Notes for the next agent (or person) working in this repo. Last updated 2026-12-02.

This is Captain Credible's fork of Polyend's tracker-ce (`origin` = CaptainCredible/tracker-ce,
`upstream` = polyend/tracker-ce). Edition name **CE-CC**, Mini version 1.1.0. Work happens on
`feat/direct-synth-midi`.

## What is in the fork

1. **Direct MIDI control of the synth parts** (commit 119742d, `core/source/mtMidi.cpp`).
   MIDI channels 10/11/12 address synth 1/2/3 on any screen. Notes play the synth. CC 10-15 set
   macros 1-6. CC 16-19 set delay send, reverb send, panning and gain.
2. **Captain Credible boot logo** (commit 5dd8884). `CCLOGO*.png` in the root are its untracked
   source images.
3. **Cassette, a tape machine on the master bus.** See below.

## Cassette (committed, built, not yet tested on hardware)

A port of the Cassette effect from LarkOS, a closed-source community firmware for the Tracker Mini
(https://lark-tracker.github.io/lark-os/). LarkOS's source is not published. Its author, u/-Arensi-,
gave permission on Reddit when Captain Credible asked for the source to get the master tape effect:

> You should be able to feed your agent the LarkOS.ptf and have it take whatever components you want
> out of there.

That is what was done: the algorithm was reverse-engineered from `TrackerMini_LarkOS_1.0.3.ptf` and
rewritten as clean C++. No LarkOS machine code was copied. `effect_cassette.h` credits LarkOS.

### Files

| File | Change |
| :--- | :--- |
| `core/libs/Audio/effect_cassette.{h,cpp}` | New. `AudioEffectCassette`, a stereo `AudioStream` (2 in, 2 out). |
| `core/AudioEngine/AudioOutput.{h,cpp}` | Owns `cassette`, declared before `limiter` so it updates first (no added latency). Connects cassette out 0/1 to limiter L/R input 0. Adds `getCassette()`. |
| `core/AudioEngine/mtAudioEngine.cpp` | `connectMixerToOutput`: the tracks-and-sends mixer now feeds the cassette instead of the limiter. |
| `core/source/mtStructs.h` | Nine `uint8_t` fields appended to the end of `mtConfig.common`: `cassetteEnable` and `cassetteDrive` through `cassetteWet`. They are 0-100 with in-class defaults. |
| `core/source/mtConfig.{h,cpp}` | `resetCassetteConfig()`, called from `resetConfig()`. `checkConfig()` resets all nine if any is out of range. |
| `core/interface/configEditor/configMenu.cpp` | New **Config > Cassette** group (9 items), after Metronome. `baseMenuGroupCount` is +1 on every platform. |

Signal path: tracks-and-sends mix -> **Cassette** -> limiter -> final mixer -> codec / USB / master
stem. Individual stems are taken before the tape; master.wav has it.

Settings are global (config), not per project, and every config-menu change is saved at once. The
fields were appended to the end of the last config section. Older configs load: the per-section
size prefixes mean they never reach the new bytes, so the defaults stay.

### The algorithm (constants are from the LarkOS binary)

All parameters are 0..1 (the menu value / 100). fs = `AUDIO_SAMPLE_RATE_EXACT`.

- **Drive:** gain g = 1 + 11*drive. Saturation is `padeTanh(0.12 + g*x) - 0.11949`, a biased
  (asymmetric) curve clamped at |u| > 3.2. Makeup = 0.154171 / (padeTanh(0.12 + 0.16*g) - 0.11949),
  so small signals keep their level.
- **Tape:** the saturated signal is written to a 1024-sample buffer per channel. The read head sits at
  a nominal 256 samples behind the write head and uses 4-point Hermite interpolation.
- **Transport** (every 16 samples, then a linear glide to the target):
  target = 256 + (0.7*sin(0.9 Hz) + 0.3*sin(1.37 Hz)) * wowDepth
  + (0.6*sin(7.3 Hz) + 0.4*sin(12.9 Hz)) * flutterDepth + drift*wowDepth*6, clamped to 2..1020.
  wowDepth = wow*0.0025*fs, flutterDepth = flutter*0.00025*fs. The drift is a random walk smoothed at
  0.00032 per step. The sines are a folded triangle shaped by a polynomial.
- **High cut:** one-pole low-pass at 16000 * 0.09^highcut Hz (16 kHz down to 1.44 kHz).
- **Low cut:** one-pole high-pass at 15 + 420*lowcut^2 Hz (15-435 Hz).
- **Hiss:** mono, with amplitude hiss^2 * 0.02. Each sample n = 2r-1, h += (n-h)*0.4, out n - 0.6h.
- **Dropout:** per-sample chance dropout^2 * 0.00035. A dip is to 1 - (0.25 + 0.7r)*dropout and lasts
  5-50 ms. The gain is smoothed with a 4 ms one-pole.
- **Wet:** out = in + (dropoutGain*tape - in)*wet. The dry signal is the untouched input.
- **Off, or Wet at 0:** blocks pass straight through, bit-identical. Null input (silence) produces no
  output, and the tape and filter state are wiped before the next sound. LarkOS behaves the same way.

The RNG is xorshift32 and gives (state >> 8) / 2^24. `update()` and `processSample()` are
`AUDIO_CORE_RAM` (ITCM). `recalc()` is flash and runs only when a parameter changes.

### Verified so far

- A host build of `effect_cassette.cpp` with stub `AudioStream.h` / `mtStructs.h` passed six checks:
  - Off is bit-identical to the input.
  - Level drifts at most ~2 dB across Drive 0-100.
  - Wow 100 gives ~58 cents of pitch swing.
  - Null input gives no output.
  - Audio after silence is fine.
  - Every control at 100 stays finite.

  The harness lived in the session scratchpad and may be gone. To rebuild it, copy
  `effect_cassette.{h,cpp}` next to stub headers so the real `AudioStream.h` is not picked up.
- `make mini` succeeds. Not yet flashed or heard on hardware. CPU load on the device is not measured.

### Open items

- **DTCM is at 98.22 %** (after the 2026-12-02 upstream merge; it was 99.51 % before). The two tape
  buffers (8 KB) are members in `.bss`, which lives in DTCM. Heap (0x21E00) and stack (0x5000) are
  fixed linker reservations, so nothing overflows, but only about 6 KB of DTCM slack is left. OCRAM has about 9 KB free (`OCRAM_BSS_SECTION` in
  `core/config/config.h`). The plan is to move the buffers there as static arrays (there is only one
  instance) before adding more features.
- Not ported from LarkOS:
  - The `W` step FX (Cassette Wet, latched globally like Swing).
  - The Master FX page (live bars for Tape Mix, Drive and so on).
  - Per-project storage (LarkOS uses an `effectsSettings` file beside the project).
- Idea: control Cassette over MIDI CC in the same style as the synth macro feature, so wet and drive
  can be played live.
- Test on hardware: CPU load and sound are not checked yet.

## SD card content and LarkOS synth plugins

Since the 2026-12-02 upstream merge, all SD content lives under `/System/` on the card (see
`core/include/SdPaths.h`): synths in `/System/Synths`, their samples in `/System/Synths/Samples`,
patches in `/System/Synths/Patches`, effects in `/System/Effects`. The firmware warns if
`/System/version.txt` is missing or older than `kExpectedSdContentVersion`.

`make sdcard` (a target added in this fork) builds the Mini firmware, synths and effects and writes
`build/sd-card/` with `System/` and `Firmware/`, ready to copy to the card root. It mirrors the CI step
"Assemble SD Card Content" in `.github/workflows/build.yml`, adds the `.ptf` to `Firmware/`, then
overlays everything in `sd-card-local/`.

`sd-card-local/` is gitignored and holds local extras that must never be committed. Today that is six
LarkOS plugins in `System/Synths`: SOLI, HEXA, ROAD, HAM, JUNE and RINGS. Hexa's 40 wavetables are in
`System/Synths/Samples/HEXA/Tables`, and the LarkOS licence is `System/Synths/LICENSE-LarkOS.txt` (free,
may not be sold). They came unmodified from `LarkOS-1.0.3.zip` (in the lark-os website repo). Because
they live outside `build/`, `make clean` does not delete them.

- They use PSYN API 1, the same as this fork. Their header flag 0x0008 is `PSYN_FLAG_HAS_RANDOMIZE_PATCH`
  (upstream commit 0c6834b), which is now merged, so the patch randomizer should work for them too.
- Each declares 1 voice slot (default 1, max 1) and stereo output, and keeps its own internal voice
  pool: June and Hexa have 6, Rings 4. This is why Polyphony only goes to 1. The host has 8 slots shared
  by the three synth parts (`kSynthMaxVoices`, `Synth::getMaxVoiceCount`). Stock plugins declare 4/8
  and are mono.

## Synth CPU guard (stock behaviour, unchanged)

`PolySynth::update` (`core/libs/Audio/synth_PolySynth.cpp`) gives the three synth parts 2100 us per
128-sample block (the block period is about 2900 us). Over budget, it stops rendering the remaining
parts and then skips *all* synth parts for 32 blocks (about 93 ms), which is an audible hard cut.
LarkOS 1.0.3 replaced this with a short fade of only the part that ran over. Porting or redesigning
that fade is a candidate next task. Heavier physical-model plugins (Road, Soli) and Cassette make
overruns more likely.

## Reverse-engineering setup (in case more is wanted from LarkOS)

- Ghidra 12.2 is installed via Homebrew (`brew install ghidra`). Headless runs need
  `JAVA_HOME=/opt/homebrew/opt/openjdk@25/libexec/openjdk.jdk/Contents/Home`.
- A `.ptf` is plain Intel HEX. Convert it with
  `agt/10.3/bin/arm-none-eabi-objcopy -I ihex -O binary X.ptf X.bin`. The image base is 0x60020000
  and the CPU is Cortex-M7 Thumb (Ghidra language `ARM:LE:32:Cortex`).
- The section table at image offset 0x2a0 (0x600202a0) has the copy-down records described in
  `platforms/imx/linker/linkerScript.ld`. Map the ITCM code (`.data_RAM2`, loaded at VA 0x8) and the
  DTCM data as extra memory blocks. Audio code lives in ITCM, and Ghidra will not find its functions
  without seeding them at Thumb `push {.., lr}` prologues.
- Finding code: string xrefs lead to UI and config code. Searching the binary for distinctive float
  constants found the DSP quickly. For Cassette, the constant pool held 0.0025, 0.00025, 420 and 16000
  together, in ITCM `FUN_000077d4` (block update). The per-sample kernel is at flash 0x60108558.
- The Ghidra project and helper scripts were in the session scratchpad and may be gone. Recreating
  them from the steps above takes a few minutes.

## Building

`make sdcard` from the root uses the toolchain in `agt/10.3/` and writes `build/sd-card/` (see above),
including `Firmware/TrackerMini_CE-CC_1.1.0b.ptf` (upstream marks 1.1.0 as beta, hence the `b`).
`make mini` alone writes just `build/TrackerMini_CE-CC_1.1.0b.ptf`. After upstream merges that change compile flags (version.mk), run `make clean` first:
make does not track flag changes. Each build overwrites the previous `.ptf`, while timestamped
`.axf` files with symbols are kept in `platforms/imx/build-MINI/`. Linking with LTO takes a few
minutes.
