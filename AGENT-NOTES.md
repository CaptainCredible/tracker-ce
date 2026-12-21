# Agent notes: CE-CC fork

Notes for the next agent (or person) working in this repo. Last updated 2026-12-03.

This is Captain Credible's fork of Polyend's tracker-ce (`origin` = CaptainCredible/tracker-ce,
`upstream` = polyend/tracker-ce). Edition name **CE-CC**, Mini version 1.1.0. Work happens on
`feat/direct-synth-midi`.

## What is in the fork

1. **Direct MIDI control of the synth parts** (commit 119742d, `core/source/mtMidi.cpp`).
   MIDI channels 10/11/12 address synth 1/2/3 on any screen. Notes play the synth. CC 10-15 set
   macros 1-6. CC 16-19 set delay send, reverb send, panning and gain.
2. **Captain Credible boot logo** (commit 5dd8884). `CCLOGO*.png` in the root are its untracked
   source images.
3. **Cassette, a tape machine** (from LarkOS), now an insert effect. See below.
4. **Insert effects, ported from Tracker Enhanced.** See below.

## Cassette (an insert effect since 1.1.8)

A port of the Cassette effect from LarkOS, a closed-source community firmware for the Tracker Mini
(https://lark-tracker.github.io/lark-os/). LarkOS's source is not published. Its author, u/-Arensi-,
gave permission on Reddit when Captain Credible asked for the source to get the master tape effect:

> You should be able to feed your agent the LarkOS.ptf and have it take whatever components you want
> out of there.

That is what was done: the algorithm was reverse-engineered from `TrackerMini_LarkOS_1.0.3.ptf` and
rewritten as clean C++. No LarkOS machine code was copied. `fx/cassette.h` credits LarkOS.

### Files

| File | What |
| :--- | :--- |
| `core/libs/Audio/fx/cassette.{h,cpp}` | The tape machine: `cassette::Machine` (plain data, see the boot trap below), `init`, `setParams`, `process(machine, tape, l, r, n)`. `r` may be null (mono). |
| `core/libs/Audio/fx/insertFx.{h,cpp}` | Insert type `kCassette` (appended after `kReverb`), 9 parameters in `CassetteParam` order: Drive, Wow, Flutter, Hiss / Dropout, Stereo, Low cut, High cut / Mix (0-127). `State::tape` holds the machine; the slot's delay line (2 x 1024 floats) is its tape. |
| `core/libs/Audio/fx/insertChannels.cpp` | `widensStereo()`: a Cassette with Stereo above 0 makes a mono channel stereo. |
| `core/FileManager/InsertsFile.cpp` | `adoptLegacyMasterCassette()`, see below. |

History: 1.1.0-1.1.7 had Cassette as a global master effect (`AudioEffectCassette` between the master
mix and the limiter, set in Config > Cassette and on a Shift + Delay master page). In 1.1.8 it became
an insert effect, usable on any track, synth part or the master, saved per project. The global
version, its config menu and its master page were removed. The ten `cassette*` fields stay at the end
of `mtConfig.common` so configs keep their layout. On the first workspace load, if `cassetteEnable`
is on, `insertsFile::adoptLegacyMasterCassette()` puts a Cassette with the same settings into the
first free master slot, turns `cassetteEnable` off and saves the config (so it happens once). The
rewrite was checked on the host: bit-identical output to the old master effect at Stereo 0, 60, 100.

### The algorithm (constants are from the LarkOS binary)

All parameters are 0..1 (the insert value / 127). fs = 44117.65 (`AUDIO_SAMPLE_RATE_EXACT`, kept for
identical sound; the Mini really runs at 44100, a 0.04 % difference).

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
- **Stereo** (this fork's addition, not in LarkOS): the left tape is read by head A, the right tape
  by head B. At 0 head B copies head A every control step, so the output is bit-identical to the
  version without Stereo (checked on the host). Above 0 head B uses the same LFOs with phase offsets
  of stereo * {0.5, 0.37, 0.5, 0.29} cycles and a drift blended from A's towards its own by stereo.
  The side signal is then widened by (1 + stereo), which doubled the audible L/R pitch difference
  (Wow 30, Stereo 100: about 21 cents rms between the sides).
  Hiss on R blends towards independent noise by stereo. A first version mixed both heads into each
  side with pan gains; that comb-filtered and lost up to 3 dB mid-range, so it was dropped. Host
  measurements: level flat within 0.01 dB at every setting; L/R correlation of a 440 Hz tone at
  Wow 30 is 1.0 / 0.71 / 0.23 / -0.11 at Stereo 0 / 25 / 50 / 100, 60 Hz stays above 0.95.
- **Wet:** out = in + (dropoutGain*tape - in)*wet. The dry signal is the untouched input.
- **Off, or Wet at 0:** blocks pass straight through, bit-identical. Null input (silence) produces no
  output, and the tape and filter state are wiped before the next sound. LarkOS behaves the same way.

The RNG is xorshift32 and gives (state >> 8) / 2^24. `update()` and `processSample()` are
`cassette::process()` runs per insert block from flash (not ITCM). `setParams()` runs only when a
parameter changes.

### Open items

- Not ported from LarkOS: the `W` step FX (Cassette Wet, latched globally like Swing).
- Idea: control Cassette over MIDI CC in the same style as the synth macro feature.
- CPU: every Cassette slot costs about as much as the old master one; several at once on the Mini
  are not measured yet.

## Insert effects (from Tracker Enhanced; works on hardware since 1.1.7)

Ported from Tracker Enhanced (https://github.com/llozd/tracker-enhanced, MIT, like CE). Three
insert slots on each of 12 channels: 8 sample tracks, 3 synth parts, master. The DSP (`fx/`),
`AudioEffectInsert` and the Inserts page are Tracker Enhanced's code, copied and adapted; the
headers credit it.

| File | Change |
| :--- | :--- |
| `core/libs/Audio/fx/insertFx.{h,cpp}`, `insertChannels.{h,cpp}` | Copied. Effect types, parameters, DSP; channel state and the 4-reverb pool in EXTERNAL_RAM. |
| `core/libs/Audio/effect_insert.{h,cpp}` | Copied, plus `setMonoInput()` / `widensMono()` (ours, see below). |
| `core/include/platformFeatures.h` | Copied. `FEATURE_REALTIME_FX` is 1 on `PLATFORM_IMX`. |
| `core/libs/NewDisplay/eqCurve.cpp`, `eqCurveControl.h` | Copied. `controlIdEqCurve` added to `displayStructs.h`. |
| `core/AudioEngine/AudioVoice.{h,cpp}` | `insert` between `filter[ch]` and `amplifier[ch]`. The delay/reverb sends (`connectVoiceToMixer`) tap the insert's outputs instead of the filter, so sends carry the inserted sound, as on the synth parts. |
| `core/AudioEngine/AudioOutput.{h,cpp}` | `masterInsert`, declared before the limiter. |
| `core/AudioEngine/mtAudioEngine.{h,cpp}` | `init` attaches each insert to its channel; `setInsertSlot()`, `refreshInserts()`. Master path: mix -> **inserts** -> limiter. |
| `core/libs/Audio/synth_PolySynth.cpp` | Runs the part's inserts on the rendered buffer; a part with inserts is not skipped as silent, so tails ring out. |
| `core/interface/masterParams/masterInserts.cpp` + hooks in `f/gMasterParams.cpp` | The **Inserts** page, fourth master mode (Master button cycles Master -> Mixer -> Mixer FX -> Inserts; Mini menu lists 4 modes). |
| `core/FileManager/InsertsFile.{h,cpp}` + open/save/load hooks | Storage, below. |

**Storage, and CE project compatibility.** Tracker Enhanced grew the project file; stock CE rejects a
larger project file, so here the slots live in `mtInsertSlots` (EXTERNAL_RAM, `mtStructs.h`) and are
saved in a separate `inserts` file (header "INSR", version 1, fixed size), in `Workspace/` and in each
project folder, the way patterns metadata is handled. Workspace save writes it; project save copies
workspace -> project; project open copies project -> workspace (a project without the file removes the
workspace one); workspace load reads it and calls `engine.refreshInserts()`; new project clears it.
Stock CE ignores the file and plays the project without inserts. Loaded values are clamped to each
parameter's range; unknown effect types load as empty.

**Mono sample voices (ours).** CE plays a mono sample on the left channel only and `AudioStereoMirror`
copies L to R after the amplifier. The insert is told the voice is mono (`AudioVoice::setStereo`):
it ignores the right input, processes mono, and only when a slot widens (chorus, reverb) feeds L into
both sides and outputs stereo; the mirror then passes R through (`followInsert`). So widening inserts
work on mono samples, and mono voices with non-widening inserts cost no extra CPU.

**Memory.** `SAMPLE_MEMORY_SIZE` is 768 KB smaller to make room for the insert state in EXTERNAL_RAM
(99.65 % used). DTCM 98.36 %, ITCM 51 %.

**Boot trap 1, the one that actually hung the Mini (found 2026-12-03 after a long bisect).** The
SDRAM controller is only configured in `main()` (`BOARD_InitBootPeripherals()`,
`PlatformTrackerIMX.cpp`), but C++ global initialisers (`__libc_init_array`) run before `main()`. Any
object in EXTERNAL_RAM whose type has member defaults (`int x = 0;`, `= {}`) or a constructor gets a
global initialiser that writes SDRAM too early: the firmware hard-faults before the display is reset,
so the bootloader's "100%" stays on screen and later boots are blank. `__NOINIT` does not prevent it.
So: types placed in EXTERNAL_RAM must be trivial (no member defaults, no constructor); clear them at
runtime. `strInsertSlot` and `strEqCurve` are kept trivial for this reason. To check a build, look at
every `_GLOBAL__sub_I_*` for literal `0x8xxxxxxx` addresses and confirm they are only stored as
pointers, not written to (two existing ones in the sample editor and `measureBuffer` only store
addresses). Bisect evidence: the build without inserts booted; adding back only the insert code, with
nothing calling it, hung.

**Boot trap 2.** `PlatformTrackerIMX.cpp` starts the audio
hardware, and the audio callback runs `update_all()`, *before* `Tracker::init()` -> `engine.init()`.
So every `AudioStream::update()` must be safe before the engine is set up. The insert state is
`__NOINIT` EXTERNAL_RAM (random at power-on), so `insertChannels.cpp` keeps a `channelsReady` flag
(DTCM .bss, zeroed by startup) and passes audio through until `initChannels()` has run.

Open items: test on hardware (CPU with several reverbs, the Inserts page on the Mini screen, saving
and reopening a project, opening one on stock CE).

## Filter and Comb inserts (1.1.26)

Ordinary insert types (any channel and the punch-in slots), appended after kFadeToGrey, family EQ.
- **Filter** (`runFilter` in insertFx.cpp): Mode LP/HP/BP, Slope 6/12/24 dB, Flavour Clean (TPT
  one-poles for 6 dB, Cytomic SVF for 12, two in series for 24 with the resonance on the second),
  Ladder (zero-delay 4-pole ladder, soft clip at the feedback point, slopes and HP/BP mixed from the
  taps Oberheim style, bass made up as resonance rises) or Dirty (the SVF with its band state
  saturating); Cutoff 20 Hz-20 kHz, Reso, Drive (x1-x8 into a soft clip), Mix. Punch macro default:
  Cutoff. Host-measured slopes: 6/12/24 dB per octave.
- **Comb** (`runComb`): feedback comb on the slot's delay line (so 45 Hz is the lowest), Comb+ or
  Comb- (inverted feedback: odd harmonics an octave down), Freq 45 Hz-5 kHz, Feedback (to 0.97, wet
  scaled by sqrt(1 - fb), soft-clipped), Damp (low pass in the loop), Mix. Punch macro default: Freq.

## USB stereo out, mixer mic, note-following filters, Noise Gate (1.1.65-1.1.73)

> **1.1.95 (upstream merge):** our 2-out code was replaced by upstream's. The list is now upstream's
> order: 0 Off, 1 In, 2 Out 2ch, 3 Out 28ch, 4 In/Out 2ch, 5 In/Out 28ch, plus `usbSpeedMode`
> (0 High, 1 Full; appended at the END of `common`, after `autoSliceSensitivity`). Channels go
> through upstream's `UsbImpl::setAudioOutChannels` -> `g_UsbState.audioOutChannels` and
> `USB_UpdateAudioDescriptorsForState`. `readConfig` remaps a saved common block too short to hold
> `usbSpeedMode` from the old order (2->3, 3->5, 4->2, 5->4). Kept from ours: the 1.1.71 fixed
> 44.1 kHz clock (descriptor bmControls 0x05, GET/SET_CUR freq forced). The text below is history.

- **USB audio 2 out**: `usbAudioMode` 4 Output (2 out) and 5 In/Out (2 in, 2 out), Mini only
  (`kUsbAudioList[6]`; mk66 keeps 4). `usbAudioChange` calls `Usb::setAudioOutChannels(2 or 28)` ->
  `setUsbAudioRecChannels` (audio_unified.c): the IN ring's stride and length follow the channel count,
  `fillUsbAudioChannelData` drops channels past it (master is USB 0/1), and
  `USB_DeviceGetConfigurationDescriptor` patches bNrChannels and bmChannelConfig (0x03 FL/FR for 2)
  before copying the audio descriptors. Applied on the reconnect that `usb->reset()` causes.
- **Sample rate**: the clock is fixed at 44.1 kHz. GET_CUR always answers 44100 (SET_CUR used to be
  stored and echoed), and the clock source's bmControls is 0x05 (frequency read-only, was 0x07).
- **iPhone dropouts were power**: straight into an iPhone 17 Pro there were about 150 ms gaps at random
  moments. Through a powered hub it ran 30 min clean. The firmware can't set the charge current
  (MAX17262 is only a fuel gauge) and declares bMaxPower 100 mA. A 1 ms packet interval and USB
  diagnostics were tried (1.1.70, 1.1.72) and removed.
- **Mixer mic**: `mtConfig.common.lineInSource` (0 line, 1 mic, appended). Global Mixer 3/3 has a
  `lineInSourceScreenPosition` column after Line In (button 4 toggles; synths moved to buttons 5-7,
  all eight columns used). `setInputConfigOutsideRecorderInterfaceModule` picks the codec input; mic
  gain = `mtProject.values.gainMicLow` mapped as the recorder does, also applied on project load.
- **Comb / WaveFilter CH** (`kCombChannel`, `kWaveChannel`, appended, OFF default): `followNote` reads
  `notebus::heldHz`, keeps the last pitch in `State::noteHz`. WaveFilter re-prepares its peaks when
  the note changes; Comb computes its delay per block (45 Hz-5 kHz).
- **Noise Gate** (`kNoiseGate`, appended type, Dynamics, `isDynamics` for the GR meter): peak detector
  with a 10 ms fall (channel or SC bus), opens above THRESH, closes 6 dB under once HOLD has run out,
  gain eases between 1 and RANGE at ATTACK/RELEASE. State: env detector, env2 gain, hold[0] open,
  count the hold. Animation `drawNoiseGate` (doors).
- Config > Info: `sd-card/System/info.txt` starts "Captain Credible OS based on"; the fallback text too.

## Row moves, bypassed cells, LFO to macros (1.1.61)

- Shift+Up/Down: `insertsSwap(channelStep, slotStep)` swaps with the same slot on the next row in
  picker order. Insert rows swap with insert rows and PFX1 with PFX2, never across that boundary.
- Overview `bypassed[row][col]`: the name is drawn in colour 0 (the background) on the empty-slot
  colour.
- Macro page labels: MACRO A1 / A1 AMT / MACRO A2 / A2 AMT, then the same for B.
- The LFO can target a macro: `lfoTo` kInsertParams+1 or +2 (older firmware's sanitize resets those
  to none). `insertfx::kModMacroA/B` = kParams/+1, and none is now `kModNone` (0xff). In
  `processChannel` the LFO adds `lfo x amount x 0.5` to the macro's value (-100..100, around the
  pattern's value or 0) before the destinations, and the Asplode press follows that value. UI
  targets `kUiTargetMacroA/B` (30/31) appear only on insert slots' LFO TO.

## Bypass, swap, copy/paste, remembered slots, macros A/B, Ring Mod (1.1.59-1.1.60)

- **Inserts file version 5**: `strInsertSlot` gains 8 bytes: `bypass`, and macros A/B with two
  destinations each (`macroTo` from 1.1.55 is A's first; `macroAmt`, `macroTo2/Amt2`,
  `macroBTo/BAmt`, `macroBTo2/BAmt2`). Versions 2-4 slots are `kVersion4SlotSize` and load with
  `setInsertV5Defaults` (amounts 100, the rest none). Use `emptyInsertSlot()`, not `strInsertSlot{}`
  (amounts 0). Punch slots: `bypass` took `spare[0]`, so no punch-file change.
- **Macros** are relative ("depth from knob"): a destination's param = knob + amt% x macro/100 x range,
  clamped, and both macros add. Macro 0 or -1 leaves the knob. `Channel.macroTo/macroAmt[slot][m][d]`
  and `macro[slot][m]`. The Asplode insert is pressed while macro A > 0. Pattern fx:
  `FX_TYPE_MACRO_1..3` are now 1A-3A, and `FX_TYPE_MACRO_1B..3B` are appended ("K/N/W - Macro 1B-3B").
  FX_COUNT is 60, FX_MAX 61. Dispatch: `k = type - MACRO_1`, slot `k % 3`, macro `k / 3`.
- **Inserts page**: insert slots have an LFO page, then a page each for macro A and B (A TO 1, A AMT 1,
  A TO 2, A AMT 2; `kMacroParamBase - k` pseudo params), then OUTPUT for tracks/synths. The
  Effect button on the already-selected Effect toggles bypass (label "Bypassed"; the overview cell
  goes grey; `processChannel` skips it; punch treats it as Off). Shift+Left/Right swap the slot with
  its neighbour (both set to Off first so pools and one-of-a-kind checks never see two). Copy /
  Shift+Copy is a clipboard (full slot within inserts or within punch rows; type+params across).
  Each slot remembers its last 4 non-default effects (`rememberedInserts/Punch`, SDRAM, cleared
  when `insertsFile::generation()` changes); the picker restores one instead of the defaults.
- **Ring Mod** (`kRingMod`, family Drive): SOURCE SINE/TRI/SQUARE/SC1-SC3, FREQ (hz), SPREAD (right
  carrier up to +1/2 octave), LEVEL, MIX. An SC source multiplies by the bus's last block (x2).
  It widens when SPREAD > 0 on an internal carrier.
- **Smear HOLD v2**: per-bin running phases (`phase[kBins]` uint16, +k/4 turn a hop plus a random
  drift of up to 1/16 turn, x(1 + 3 DIFFUSE)), levels blurred on the first held frame (1 + 10 SMEAR
  passes, power kept), and a slow per-bin wobble (0.4..1.6, a new point every 24 frames). No makeup
  gain. Envelope modulation at the hop rate is about 7 %.
- **Animations**: Chorus (voices as drifting waves), Flanger (sweeping comb), Phaser (gliding
  notches), Ring Mod (scope: input, carrier, product). `drawMotion` is gone.

## Group buses GRP1/GRP2 (1.1.58)

- Insert channels `insertfx::kGroup0/kGroup1` = 13/14. PFX1/PFX2 moved to 15/16, and
  `kInsertChannels` is 15 (still == `kPunch`). Inserts file version 4 has 15 channels plus
  `groupOf[12]` at the end (`mtInsertGroupOf[11]`: 8 tracks, then 3 synth parts; 0 mix, 1 GRP1,
  2 GRP2). Versions 1-3 load with empty groups and everything to the mix. `mtInsertGroupOf` lives in
  zeroed DTC bss, not SDRAM.
- Mixer: `groupBus[2][L/R]` (AudioMixer<11>, all gains 0) and then `groupInsert[2]` (stereo
  AudioEffectInsert), into new tracks-mixer inputs `kGroupInput + g` (the tracks mixer is now
  AudioMixer<14>, explicitly instantiated in mixer.cpp). They are declared before the tracks mixer so
  they update first. Every voice's and synth part's panning amps feed both group buses.
  `audioEngine::refreshGroups()` (called from `refreshInserts`) sets each source's tracks-mixer gain
  to 0 and its group bus gain to 1 when routed. `handleNoteOnPanning` and the engine init use
  `audioEngine::mainGain(source)` instead of 1. Sends (pre-panning, from the voice insert) and the
  punch bus are unaffected: the sends stay per track, before the group.
- Inserts page: rows G1/G2 between IN and PFX1 (overview `kRows` 17). Track and synth rows end with
  a page holding OUTPUT (MAIN/GRP1/GRP2, `kRouteParam`). An empty slot shows only that page.
- Room: `UNDO_CAPACITY` went from 20 to 17 (~49 KB) for the groups' delay lines (6 x 8 KB).
- **Later, if needed: a delay-line pool.** Every insert slot (17 channels x 3) has its own 8 KB
  delay line (`insertChannels.cpp` `delayLines`, ~420 KB of SDRAM). Only Chorus, Flanger/Phaser, Comb,
  Cassette, Disperser, WaveFilter, Shifter, Speek, Smear and the Vocoder use it. Shared pool, like the
  reverbs: `setSlot` takes a block (cleared) only for those types, gives it back on change/clear,
  refuses with a popup ("N delay effects at most") when empty, and the loader drops extras as it does
  a 5th reverb. The cap counts all those types together, not per type: Smear's own limit of 4 still
  applies and counts toward it. A pool of 16 frees ~290 KB, enough to give undo back its 20 steps and
  leave room for more. It only saves SDRAM: the insert delay lines were never in fast RAM. DTC (97%)
  is mostly stock: the send reverb's `internalRamReverbBuff` (32 KB), the audio engine and
  instrument players.

## Insert macros, Asplode/Grey inserts, HOLD, Speek NOTE (1.1.54-1.1.57)

- **Asplode2** LENGTH: `5 * len²` V, so up to 1 s (5 V) and still fine at the short end (was 0.6 V
  straight). Its animation shows the OG Asplode burst in the top half (`drawAsplodeBurst`, scale 0.5)
  and the tape strip in the bottom half.
- **HOLD** (append-only params, 0 = old behaviour): Reverb param 5 (`kReverbHold`) shuts the input
  out (`SetInputGain(0)`) and runs the loop at time 0.999 with no LP. Smear `kSmearHold` freezes the
  levels, gives new random phases every frame (×1.35, since the overlaps add in power) and silences
  bins outside LOW..HIGH. Both keep sounding with no input: `AudioEffectInsert` only sleeps once the
  output is silent too.
- **Insert macros**: `strInsertSlot.macroTo` (was `reserved`, always 0) is 0 for the type's default
  (`insertfx::defaultMacro`, a table in insertFx.cpp, one per type), 1..16 for param+1, and
  `kInsertMacroNone` (255) for none, so no file version change was needed. `Channel.macroTarget/macro`
  hold the target and the value (-1 = the knob's). `processChannel` applies the macro first, then the
  LFO around it. Pattern fx `FX_TYPE_MACRO_1..3` (list "7/8/9 - Macro 1-3", FX_COUNT 57, FX_MAX 58)
  call `insertfx::setMacro(kTrack0 + row, slot, value)` (sample tracks 0-7 only). `Sequencer::stop`
  calls `releaseMacros()`. Inserts page: MACRO is on a second LFO page for insert slots (targets are
  params + NONE, no envelope targets).
- **Asplode, Asplode2 and Grey as track inserts**: `isPunchEngine` (all four engine types) vs
  `isPunchOnly` (Tape Stop only). There is one of each kind anywhere: `setSlot` checks every channel
  (punch and inserts), and the Asplodes share the ring (`punchKind`). `processChannel` runs them
  through `punch::runInsert`: the Asplodes are pressed while the slot's macro > 0 (5 ms fade,
  `insertFade`), Grey runs all the time. Mono channels get a copy in `monoR` and are folded back.
  `setMacro(>0)` wakes a sleeping channel. They count as stereo wideners. Refusal popup: "Already in
  use".
- **Note bus** (fx/noteBus): the last note held per MIDI channel 1-16. It is fed by `sendMidiNoteOn/Off`
  (non-synth, before the render-mode return, so exports follow) and by the jack/USB note handlers
  (raw pitch, before any filtering). `Sequencer::stop` releases all. Speek EXCITE `NOTE` (index 3)
  buzzes at the held note on CH (`kSpeechChannel`, 1-16, appended) with TUNE as an offset, and is
  silent with no note.

## Smear, WaveFilter, Shifter TRACK (1.1.53)

- fx/fft: a 512-point real FFT (a 256-point complex radix 2 and the split), twiddles in fftTables.h
  (generated, const: flash). forward packs bins 0 and N/2 into data[0], data[1].
- Smear (kSmear, fx/smear): mono, 512-point frames every 128 samples, periodic Hann in and out (from the
  FFT table: the 4x overlap sums to exactly 1.5), 512 samples of latency. Per bin: the level smoothed over
  frames (SMEAR); QUALITY groups bins (sharing their power), rounds levels (up to 9 dB steps, fast
  log2/exp2), drops bins below a floor under the loudest, cuts above 20 kHz down to 5 kHz. DIFFUSE turns
  the phases (the FFT's sin/cos table). LOW..HIGH: bins outside pass. Its state (in, out, work, levels)
  fills most of the delay line. At most kSmearMax (4) at once: setSlot refuses kSetSlotTooMany.
- WaveFilter (kWaveFilter): up to 32 parallel RBJ band passes (0 dB peak) at FREQ x k^stretch, levels
  from a built-in table at SCAN (waveAmp), normalised to the loudest. Makeup: 1 / sqrt(white noise's
  power through the peaks), times a measured overlap factor min(1.75, 0.48 (Q/2)^0.49), capped at 60.
  Coefficients and states on the delay line; prepareWaveFilter on a parameter change.
- Shifter TRACK BETTER: YIN on a 192-point, 8-sample-averaged copy (Memory.low), threshold 0.15, a 768-sample
  refine, the median of the last three periods, the pitch held through 3 unpitched looks.

## Shifter, SpeechChip, Disperser 96 stages (1.1.51)

Both new effects keep all their state in the slot's delay line (8 KB, zeroed by reset), as a struct
(`Memory` in fx/shifter.cpp and fx/speechChip.cpp, static_asserts on the size).
- Shifter (kShifter): TD-PSOLA on the input as mono. An int16 ring of 3072 samples (70 ms), YIN every
  other block on every 4th sample (11 kHz, periods 40..700 samples), refined at the full rate. Grains are
  two periods long (Hann, Bhaskara's sine), centred on marks a period apart in the input, laid down
  period / ratio apart; read at the formant ratio (0.5..2, clamped) they move the formants. LOCK: the
  formant ratio includes the pitch's. Unpitched: fixed 300-sample grains at the latest input. SLOPPY:
  uneven spacing, slower tracking, and over 50% the deepest dip anywhere (octave jumps). Output scaled
  by sqrt(formant / ratio): between a smooth sound's and a voice's right level.
- Speek (kSpeechChip, "SpeechChip" until 1.1.52): the input averaged down to 7.35/11/22 kHz (SR) and pre-emphasised (0.9375)
  into a float ring of 1024; each frame (RATE 10..200 Hz), a 23 ms Hann-windowed autocorrelation,
  Levinson-Durbin to ORDER reflection coefficients, each quantised to BITS in its arcsine; the level from
  the quantised prediction gain. Excitation: pulses (sqrt(period) each: unit power) at the tracked pitch
  (YIN at 5.5-7.4 kHz; noise when unvoiced) or at 110 Hz + TUNE (BUZZ), or noise. Lattice synthesis,
  de-emphasis, held between chip samples (the aliasing is wanted), TONE low pass.
- Disperser: up to 96 all-passes (6 x 96 floats of coefficients and states).

## Vocoder on ice, Gater custom pattern, Disperser 48 stages (1.1.50)

The Vocoder doesn't work well enough: `insertfx::kVocoderEnabled` false and `CE_VOCODER` 0 in insertFx.cpp
(both, a static_assert ties them). Its type stays (append only); `isHidden()` keeps it out of the picker
(`pickerCount` in masterInserts.cpp), and a slot that holds one passes the sound through.
Gater (was Trance Gate): PATTERN 12 is CUSTOM, its 16 steps in BITS 1-8 / BITS 9-16 (params 12, 13),
which the page doesn't show: `shownParams()` (pages, LFO and macro targets). STEP picks a step;
ON/OFF shows that step of the pattern playing (`gateStepOn`, not the stored value) and setting it copies
a preset into CUSTOM first (`setGateStep`). `gateMask(params)` gives the pattern playing.
Disperser: up to 48 all-passes (coefficients at delay[0..96), states after).

## SC Send DRY (1.1.49)

SC Send's third parameter DRY (-60..0 dB, -60 shown and run as OFF) sets what the channel passes on,
after the send. 0 dB is full, so a file from before it (params[2] = 0) plays as it did.

## Noise Rect, Disperser, Trance Gate (1.1.48)

Types kNoiseRect, kDisperser, kGate (append only). Noise Rect keeps its noise filter and DC blocker in
`e.lp/e.hp/e.hold`, its noise seed in `e.count`. Disperser: up to 24 RBJ all-passes per side, coefficients
(prepare) at `e.delay[0..48)`, states after them; no delay line → passes through. Trance Gate reads
`fx/songClock`: the sequencer's row (globalPos + (uStep-1)/48) and rows per sample from
`getStepPeriodMs`, set once a block by `updateSongClock()` (mtAudioEngine, also in the offline render).
Playing, the clock follows the sequencer (jumps over half a row resync, else 10% a block); stopped, it
free-runs at the tempo. A step is 1/32..1/4 (a row is a 1/16). Patterns are 16-bit masks in insertFx.cpp
`kGatePatterns`, mirrored as strings in animEffects.cpp drawGate (keep them in step). R SHIFT > 0 makes the
channel stereo (widensStereo). kDescs uses literals (tools/animsim parses them), guarded by static_asserts.

## Sidechain buses, SC Send, Vocoder (1.1.45)

`fx/sidechain`: three stereo buses, SC1-SC3, double-buffered in EXTERNAL_RAM (6 KB). `nextBlock()`
runs before every block's audio graph, live (`updateAudioBuffers`, after `punch::prepareBlock`) and in
the offline render (`mtAudioExport::updateRender`, before `artificial_isr`); senders add to this
block's half, receivers read the last block's, so it is always one block (2.9 ms) late whatever the
graph's order, and a bus nobody sent to reads null. Inserts run in 128-sample blocks everywhere
(voices, synth parts, punch).
- **SC Send** (`kScSend`, Dynamics): BUS, LEVEL; adds the channel at its place in the chain, passes it on.
- **Vocoder** (`kVocoder`, Motion): the channel is the modulator (as mono), CARRIER the bus. 16 TPT
  band passes 110 Hz-7.5 kHz on each (unity peak), envelope followers (ATTACK 0.5-60 ms, RELEASE
  5-800 ms), FORMANT shifts the carrier's bands +-12 st, WIDTH Q 12..1.5 (gain made up by sqrt Q),
  SIBILANT adds the modulator above ~4.5 kHz, GAIN 0-24 dB, MIX. Stereo carrier, stereo out (counts as
  widening). Its 244 floats of state live in the slot's delay line; `prepare()` zeroes `e.count` so the
  bands are set up again. Host-tested: silent without the modulator, about the modulator's level with it.
- **Compressors**: a last parameter SIDECHN (OFF, SC1-SC3): the detector listens to the bus (a silent
  or unused bus: no gain reduction). Appended, so older inserts files load it as 0 = OFF.

## TwinBand insert (1.1.44)

Ported from the user's TwinBand plugin (`~/test/twinband`, a clean-room take on MultiLens). Ordinary
insert type `kTwinBand`, appended after kAsplode2, family EQ. Per side a high pass then a low pass
(TPT SVFs, one each for 12 dB, two for 24 dB with Butterworth Qs), each cutoff swept between its MIN
and MAX (log) by its own LFO; a side's HP and LP swap if they cross. The plugin's 23 parameters are 16
here: four ranges per side, four rates (`lfo::hz`), then one SHAPE for all (sine from MIN, triangle,
or random = `lfo` meander), PHASE (the right LFOs' offset), SLOPE and MIX; no output gain. Cutoffs move
every 32 samples. Two new ParamFormats show real values: `kFormatHz` (0..127 = 20 Hz-20 kHz, `hzOf`)
and `kFormatLfoHz`. Counts as widening (a mono voice turns stereo). Punch macro default: MIX.
The animation is the plugin's visualiser: left cutoff across, right up, the band rectangle with a
trail; it runs the LFOs itself from the parameters (same shapes, not phase-locked to the audio).
tools/animsim reads `hz()` / `lfoRate()` entries as 0..127.

## Song previews (1.1.43)

1.1.47: Open Project shows Preview Vol (`GlobalFileBrowserConfig::previewVolumePane`, the shared
`mtConfig.general.previewVolume`) and plays a Recent entry's preview too (`onSecondaryPreviewStart`, the
folder from `cFileManager::getRecentProjectPath`). The File Manager's Preview plays a selected folder's
preview.wav (`cFileManagerModule::getPreviewPathAt`).

After a Save or Save As of its own (`afterSaveOperation == noOperationAfterSave`), the File screen asks
"Record a new preview?" with PATTERN (the song's patterns only) and LENGTH (1-30 s), No and Yes.
Yes renders `preview.wav` into the project folder with the exporter's `exportPreview` mode: master
only, `playSongFromPosition` at the pattern's first slot, stopped after the length with a 0.3 s fade
(`previewBlockWritten`), or at the song's end. It runs as `fmExportingSoundSong` so song patterns load
during the render and the progress popup shows ("Recording Preview"). Afterwards `exportSoundEnd`
puts back the pattern and song position that were open; the MIDI clock is set to internal for the
render and restored. Settings go in `preview.cfg` beside it. Project save only clears subfolders, so
both survive later saves. Open Project: hold Preview (button 2) to play the selected project's
`preview.wav` through the SD player (`onPreviewStart`). Not yet tested on the device.

 two chains and Fade to Grey since 1.1.25; Asplode since 1.1.23)

Two chains, PFX1 and PFX2, of three slots each, run in series (PFX1's slots, then PFX2's) on one bus
(the armed perform tracks, post fader). Slots are numbered 0-5 (chain * 3 + slot) in `punch::`,
`mtPunch` and the triggers. Each holds any insert effect, or Asplode, Tape stop or Fade to Grey
(punch-only, one of each over both chains), and is in only while triggered.

- **Triggers** (`core/AudioEngine/punchControl.{h,cpp}`, `punch::trigger(slot, source, value)`):
  perform FX "PFX1 Slot 1" .. "PFX2 Slot 3" (`mtPerfPunch1Slot1`..`mtPerfPunch2Slot3`, global, value
  1-100 = the macro; the first two reuse 1.1.23b's Asplowd and Asplode IDs, the first three were
  1.1.24b's Punch A/B/C), Shift+FX1/FX2 on any screen (`interfaceInputs.cpp`: PFX1 and PFX2's first
  slot, macro at 100; the FX key is swallowed until released), and the Inserts page's centre button
  on a PFX row (preview, macro left alone). `prepareBlock()` (before `update_all()`) turns them into gates and sets the bus route.
- **Routing:** the armed perform tracks, or every track when none is armed; Shift+FX uses every
  track when Config > Punch FX > Shift+FX1/2 says so (`mtConfig.common.punchShiftAll`). A synth part
  goes with a routed track whose last note played it. The bus is off when nothing needs it
  (`punch::needsInput()`: a gate, a fade-out, a spinning-up tape, or an Asplode, which records all
  the time).
- **Arming is remembered:** `cPerformEngine::turnOff()` no longer publishes the cleared state;
  `publishArmedTracks()` writes `mtPunch.armedTracks`, and the perform screen's `start()` arms those
  tracks again. Saved per project in the punch file.
- **Chain:** `core/libs/Audio/fx/punch.{h,cpp}`. The effect type and parameters are insert channels
  `insertfx::kPunch` and `kPunch2` (12 and 13, after kMaster; `kInsertChannels` stays 12 so the
  inserts file is unchanged), so reverbs come from the same pool of 4. The Inserts page shows them as
  rows PFX1 and PFX2 (top). Its effect picker skips what a slot can't take (a reverb with the pool
  empty, a punch-only effect already used) and only says why when nothing further fits. Per slot (`punch::Settings`): wet, a macro target, and an
  AD envelope (target, amount -100..100 %, attack/decay 1 ms..10 s) restarted by each trigger. The
  macro sets its target to value% of the target's range; it can target the envelope's attack, decay
  and amount. Settings move once per block (2.9 ms). 5 ms fades in and out; a slot's state is reset
  when it is triggered from silence. Parameters on the Inserts page: the effect's pages, then two
  pages (Wet, Macro, Env to, Env amt / Attack, Decay).
- **Node:** `core/libs/Audio/effect_punch.{h,cpp}` (`AudioEffectPunch`) outputs `(processed - bus) / 2`
  into the tracks mixer's extra input `kPunchInput` at gain 2 (the delta trick from Asplode: halved
  because the change can reach twice full scale). Bus and node are declared before
  `tracksAndSynthMixer`, so the change lands on the same block.
- **Asplode** (`fx/asplodeEngine`): float in place now; 2 s int16 ring. Parameters 0-127 map onto the
  patch's knobs as the 0-100 Config values did in 1.1.23b (`asplodeParams` in punch.cpp). Default macro:
  Pitch. Its old Config values (`mtConfig.common.asplode*`) are unused, kept for the config layout.
- **Asplode2** (`fx/asplode2Engine`, 1.1.27, on trial until the user confirms it): the user's intended
  Asplode. Records from the press and loops from that exact moment; the loop starts at LENGTH (0-120
  ms, Asplode's START range the other way up) and the envelope only moves its end outwards. Each pass
  keeps the length the loop had when it began (a loop whose end moved continuously would, growing as
  fast as time passes, never come round at all). DRIFT (0..1 x real time, squared knob) moves the
  start of each new pass forward. LEVEL, SPREAD, TIME, XFADE and PITCH as Asplode. Shares Asplode's
  ring, so only one of the two can be in the chains (`insertfx::punchKind`). Positions are rebased
  every second so the floats stay exact; without drift it stops recording after 2 s and keeps
  looping. Needs input only while held or fading (not all the time, unlike Asplode).
- **Pattern fx** (1.1.29-30): Punch FX1A-FX2C (`FX_TYPE_PUNCH_1A..2C`, enum 52-57, grid symbols
  1-6, value 0-100) and PFX Off (`FX_TYPE_PUNCH_OFF`, 58, symbol O, 0 = ALL, 1-6 = 1A-2C);
  FX_COUNT 54, FX_MAX raised to 55 since it bounds list indexes. `play_microStep` takes them out of
  `stepToSend` at uStep 1 (nothing else sees them): offs first, then `punch::patternOn`. They latch
  (the user's choice over holding while consecutive steps carry them) until PFX Off on that track;
  a muted/inactive track or stop (`patternReleaseAll`) lets go. `prepareBlock` ORs
  the tracks holding one into the route (armed | pattern tracks), never into `armedTracks`; the
  highest macro of all sources wins, 0 leaves the macro. Hints in `fx_hints.txt` [PUNCH_1A]...
- **Panic** (1.1.31, pattern editor's third button page, button 7): `panicAll()` in mtMidi.cpp:
  `sequencer.panicNotes()` (open notes), CC 123/120/64 on all 16 channels as notes go out, every
  synth part `silencePart` (All Notes Off + voice reset), `punch::panic()` (all trigger sources and
  pattern latches released; `punch::cutAll` skips Release and tape spin-up). Playback carries on.
- **Release** (1.1.28, slot setting RELEASE on the second punch page, 0 = off, 10 ms-10 s): after the
  trigger ends the slot stays in; the macro's parameter glides from the trigger's value back to the
  slot's own, or, with the macro on Wet or None, the wet fades out; then the usual 5 ms fade to dry.
  The Asplodes keep looping meanwhile (pressed = gate or releasing); Tape stop ignores it (Spin-up).
  Stored in `strPunchSlot.release`, the byte that was `reserved` and always written 0, so files
  are unchanged and old ones load as OFF.
- **LFO** (1.1.34, punch page 3; MOD on page 2 picks ENV, LFO or BOTH, all on the MOD TO target):
  sine, triangle, square, saw (down), random (a new value each cycle) or meander (1.1.36: an S-curve
  from the last random value to a new one each cycle, so full depth at any rate), 0.05-20 Hz, restarted by
  the trigger, moving the target either way of its value by up to Amount/2 of its range; added to
  the envelope with BOTH. The macro can target LFO RATE and LFO AMT (appended after `kTargetNone`
  so the stored targets keep their numbers). Stored in 4 bytes at the end of `strPunchSlot`: punch
  file version 3; versions 1 and 2 (slots 4 bytes shorter, same layout up to there) load with the
  defaults (ENV, sine, ~1 Hz, 50 %). `punch::liveParams` gives the animations each block's moved
  parameters; full screen goes as soon as the hand lets go (a release carries on in the window).
- **Sustain** (1.1.35, punch page 2; pages now WET MACRO MOD-TO ENV-AMT / ATTACK DECAY SUSTAIN
  RELEASE / MOD LFO-AMT LFO-RATE LFO-WAVE): 0 = the old one-shot attack/decay. Above 0 the decay
  stops there while held; let go, the envelope follows the slot's release ramp (`envFrom * rel`) to 0.
  Macro target SUSTAIN appended after LFO AMT. Punch file version 4: `envSustain` + 3 spare bytes
  (written 0); versions 1-3 load by their slot size. ENV AMT, LFO AMT and effect parameters with a
  range from minus to plus draw bipolar bars (`controlStyleValueLeftRight_100_100`).
- **Insert LFO + scope** (1.1.37): `fx/lfo.h` is the one LFO (shapes, `hz`, random, meander) for the
  punch slots, the insert slots and the scope. Insert slots get one page after the effect's: LFO TO
  (a parameter or NONE), LFO AMT, LFO RATE, LFO WAVE; free running, it moves `insertfx::Mod.target`
  per block in `processChannel` (clamped), and runs only while the channel is processed (a sleeping
  channel's LFO waits). Stored in `strInsertSlot.lfoTo` (0 none, else param + 1, so `strInsertSlot{}`
  has none) / lfoShape / lfoRate / lfoAmount: inserts file version 2; version 1's slots (4 bytes
  shorter) load with `setInsertLfoDefaults`. A new effect type resets the LFO. The Inserts page reuses
  the punch code through `modOf`/`storeMod` (an insert slot as an LFO-only punch slot).
  The scope (animPlayer, 48x96 at 2x, chip memory 124608) replaces LFO WAVE's bar. Fixed time
  scale (1.9 s), each row the range the LFO covered in it (12 substeps), so
  fast rates fill a band. Upright (1.1.39): time runs down the bar, newest at the top (a row per
  20 ms), the value across it, positive to the right; dim when the LFO moves nothing.
  A `Follower` (animPlayer) keeps a screen-side copy of a slot's `lfo::Run`, in step with the
  audio's while it moves (`punch::lfoState`, `Channel.lfo`) and running on alone when a silent
  channel isn't processed. The insert window's animation computes its LFO'd parameter from one
  too (1.1.37b read values the audio never wrote on a silent track: cutoff 0). Second Master
  Params anim control.
- **Tape stop** (`fx/tapeStop`): records from the trigger into a 1 s int16 ring and plays it back ever
  slower (Time 50 ms-3 s, Curve 1/3..3, linear at 64); the level falls below 12 % speed so a stopped
  tape is silent. Released: snaps back (the slot's fade), or with Spin-up (50 ms-2 s) restarts from
  the live input at speed 0 and hands back to dry at full speed. A very long, steep stop can lag more
  than the ring holds: recording then waits for playback and the sound jumps.
- **Fade to Grey** (`fx/fadeToGrey`, shown as "Grey"): one knob, Amount (default macro): a high pass rises to 1 kHz and
  a low pass falls to 1.2 kHz (both scaled by Narrow), a ping-pong delay (Time: a note length at the
  current tempo, `punch::setTempo` from prepareBlock) gets more send and feedback (up to 0.92 x
  Feedback, soft-limited, darkened by a low pass in the loop), and the direct sound falls by Fade. The
  delay is a 1 s int16 ring; a reset only forgets what was written (no clearing in the interrupt).
- **Storage:** `FileManager/PunchFile.{h,cpp}`, `mtPunch` (EXTERNAL_RAM): "punch" beside the project
  (workspace and project folder, hooks next to the inserts file's). A project without one gets the
  default template. On the card, `Punch FX/Default` (Config: Save current as default) and
  `Punch FX/Setup NN` (Export: next free number; Import: the number set in Config). Setups and the
  template carry the slots only, not the arming. File version 2 holds 6 slots; version 1 (1.1.24b,
3 slots) is still read, into PFX1. Built-in default: PFX1 Asplode, Tape stop, empty; PFX2 Fade to
Grey, empty, empty.
- **Memory:** SAMPLE_MEMORY_SIZE gave up 256 KB more in 1.1.25 (the user chose this over sharing Tape
  stop's ring) for PFX2 (a 14th insert channel: 24 KB delay lines + 2 KB) and Fade to Grey's 172 KB.
  EXTERNAL_RAM 99.86 % used after that (about 90 KB free). Asplode 345 KB, Tape stop 172 KB.
- Engine code is in .cpp files because GCC rejects `AUDIO_CORE_RAM` on inline header functions.
- Host test (not committed): the chain builds on a computer with stubs for `cr_section_macros.h`,
  `interruptsControl.h`, `platformFeatures.h`, the synth SDK's `fastSine`/`fastPow2`, Polyverb's
  `ssat` and the `dmb` barriers.
- **Open item (user, 2026-12-07): Asplode's Pitch "is not quite working as expected".** Works on the
  device otherwise. Not yet looked into. Things to check: the mapping (0-127 onto K6 -5..5, so the
  middle is the slowest forward speed, 1/32, and below it is reverse, which may not be what a pitch
  knob is expected to do); the prototype's own guess about speed and direction (README guess 3); and
  the reverse wrap, which follows the prototype (it computes the position from the new loop start).

## Effect animations (1.1.32)

- `core/libs/anim/`: no dependencies. `anim::Canvas` is 96x48 RGB332 (one byte a pixel, shown as is
  by the FT812), a 16-colour palette (`Colour`), a 3x5 font (`text`), ordered dither, sprites.
  `animEffects.cpp`: one draw function per effect or family, keyed by insertfx::Type's numbers
  (append only, like the enum). `anim::Input` carries the params (0..1), held/since/amount/macro,
  the level and `big` (full screen: name and macro bar on top). `State` is plain data per view.
- Sprites: PNGs in `assets/sprites/` -> `tools/png_to_sprite.py` -> `core/libs/anim/sprites.h`
  (nearest palette colour, alpha < 128 see-through; `name_WxH.png` is a sheet of frames).
- Simulator: `python3 tools/animsim/animsim.py` (Tk + PIL): builds the library into a dylib
  (`tools/animsim/bridge.cpp`), rebuilds on save of any anim source or sprite PNG, effects and
  param sliders read from insertFx.cpp's kDescs, PUNCH button/space, macro, level with a beat,
  4x/8x, 4 s GIF to build/. `--frames` renders contact sheets of every effect to build/anim_check.
- Device: `interface/core/animPlayer` renders from the main loop (`Interface::update`), 25 fps,
  only when shown, and writes the frame with `writeDataRAMG` at chip address 120000 (free: fonts
  end by ~112000 worst case, icons 110000-115162, the screenshot buffer starts at 150000); it skips
  a pass while a display list DMA is in flight. `cAnimView` (NewDisplay/animView.cpp) draws that
  bitmap with BITMAP_TRANSFORM 1/scale, NEAREST; the control is not refreshed per frame (the chip
  rereads its memory every scan), so the screen's lists do not change.
- Inserts page: param bars in the bottom half (y 226), the window (4x, 384x192) or an EQ's curve
  in the top half. Full screen (8x, 768x384 on black): `animPlayer::init` creates it before the
  modules' controls (drawn over them, under popups); shown while `punch::handSlot()` (perform,
  Shift, preview; not pattern fx) holds a slot, until `punch::status(slot).in` ends.
- Cost: render ~4608 pixel writes a frame in the main loop; the sine table (1 KB) is in DTCM.

## Boot logo and splash (1.1.26)

The power-on logo is Polyend's original again (`core/libs/images/poly_logo_172x172_L8.h` from the
initial commit; 5dd8884 had replaced it with the CC logo). Captain Credible's splash
(`assets/CCsplash.png`, 800x480) is baked in zlib-compressed by
`tools/png_to_l8.py assets/CCsplash.png core/libs/images/cc_splash_800x480_L8z.h --name cc_splash_800x480_l8z --size 800x480 --zlib`
(about 3 KB of flash). `cDisplay::begin` unpacks it with CMD_INFLATE into the display chip's RAM_G at
`splashRamAddress` (350000, L8, 384000 bytes; the info viewer and project cover reuse that area later).
The start screen (`startScreen.cpp`) draws the logo and the splash with opacities
`startScreenLogoLevel`/`startScreenSplashLevel`; `Interface::refreshStartScreen` fades them (logo
0.4 s, out over 0.4 s, splash in over 0.8 s from 0.56 s, 40 ms steps). Loading takes at least 2 s, so
the fade always completes. The progress bar and text moved to the bottom (y 420, was 280) to clear
the splash's lettering. To change the splash: replace the PNG (any 8-bit PNG; colour becomes grey)
and rerun the command.

## SD card content and LarkOS synth plugins

Since the 2026-12-02 upstream merge, all SD content lives under `/System/` on the card (see
`core/include/SdPaths.h`): synths in `/System/Synths`, their samples in `/System/Synths/Samples`,
patches in `/System/Synths/Patches`, effects in `/System/Effects`. The firmware warns if
`/System/version.txt` is missing or older than `kExpectedSdContentVersion`.

`make sdcard` (a target added in this fork) builds the Mini firmware, synths and effects and writes
`build/sd-card/` with `System/` and `Firmware/`, ready to copy to the card root. It mirrors the CI step
"Assemble SD Card Content" in `.github/workflows/build.yml`, adds the `.ptf` to `Firmware/`, then
overlays everything in `sd-card-local/`.

`sd-card-local/` is gitignored and holds local extras that must never be committed. Today that is seven
LarkOS plugins in `System/Synths`: SOLI, HEXA, ROAD, HAM, JUNE, RINGS and X0X (added 2026-12-03; it
has no patches in LarkOS). LarkOS 1.0.3 also ships RACK and PLAITS, not copied so far. Hexa's 40 wavetables are in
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
- **Line in** (1.1.41): insert channel `insertfx::kLineIn` = 12 (PFX1/PFX2 moved to 13/14; stored
  as `mtInsertSlots[12]`, `kInsertChannels` 13; inserts file version 3 has 13 channels, versions 1-2
  load with the line in empty). `AudioInput::lineInsert` sits after stereoToMono and before the gate:
  the mix (tracksAndSends input 3), the delay/reverb sends (from the gate) and the punch bus take the
  line in after its inserts; the sampler's recording queues and the limiter sidechain take it dry.
  Inserts page row "IN" between S3 and PFX1. Punch: bus input `kPunchLineInput` (after the tracks and
  synths); `prepareBlock` sets its gain to the line in's current mix gain (`getLineInMixGain`, read
  back from the mixer so mute and recording hold-back follow) so the punch's change (wet - bus)
  cancels the dry exactly. Armed by `punch::kArmLineIn` (bit 31 of `armedTracks`, saved in the punch
  file; older firmware ignores it) from the perform screen's centre button; the title then reads
  "Performance FX + LINE IN". Nothing armed = every track and the line in.

## Line in send gate setting (1.1.62)

The stock gate (`AudioInput::gate[2]`, AudioEffectDynamics, block RMS, 6 dB hysteresis, 0.3 s release)
sits only on the line in's delay and reverb sends; the dry line in and the punch bus skip it.
`mtConfig.common.lineInGate` (appended; 0 = -32 dB, the stock GATE_DB, then -40/-50/-60/-70, 5 Off =
MIN_DB) is applied by `audioEngine::refreshLineInGate()`, via `setLineInGate()` after the config is
read (`initConfigValuesAfterReadConfig`), on config reset and from Config → General → "Line in send gate".

## Boot: splash, then load (1.1.62-1.1.64)

The Mini shows a hardcoded Polyend logo before the firmware's start screen, so since 1.1.64 the start
screen has none (`startScreenLogoLevel` and the logo drawing are gone; the bitmap stays in
`display.cpp`'s table, in flash). `mtOperatingModeOpenProject` waits for
`Interface::refreshStartLogo()` (interfaceMisc.cpp): the splash fades in over 10 refreshes (0.4 s) on
black, and only then `openStartupProject()` runs. So loading, its "Opening last project..." text
(nullptr until then) and the rainbow copies (`startScreenTrail`, progress x 24 / 100, at most one more
per 40 ms) all start on the full splash and the rainbow grows from zero as the bar.

## Manual: parameter reference and audio examples

- `tools/docs/fx_params.py` writes the effect reference's per-parameter data (`fxParams`, between the
  FXPARAMS markers in docs/CE-CC-manual.html). Ranges and defaults are parsed from `kDescs` in
  insertFx.cpp and formatted as masterInserts.cpp `formatValue` shows them; the explanations, notes
  and audio captions are written in the script. Rerun it after adding or changing an effect (it
  fails if a parameter has no explanation).
- `tools/audiosim/render.py` builds core/libs/Audio/fx for the Mac (a temporary copy: the `dmb`
  barrier, Polyverb's `ssat` and the two synth SDK helpers swapped for host code) and runs
  `render.cpp`, which makes its own test sounds (drums, bass, chords, a formant voice, 120 BPM, 4 bars)
  and puts them through each effect via `processChannel` (punch engines via `punch::process`).
  Output: docs/audio/*.m4a (AAC via afconvert), `dry_<source>.m4a` for the A/B switch. Keep its
  example list and the AUDIO captions in fx_params.py in step.
- Overdrive and Digiclip divide by their drive gain: on a loud input more DRIVE is quieter (about
  -30 dB at 100%). The drive sweeps are level-matched in the renderer for that reason.
- publish_manual.sh uploads docs/audio/ next to docs/img/.

## Speek POLY and GLIDE, GLIDE on Comb and WaveFilter (1.1.74)

- `notebus` holds up to `kHeldMax` (8) notes per MIDI channel, each in a slot of its own (note + 1,
  press order) so the MIDI handlers and the sequencer interrupting each other can't corrupt the list.
  `heldHz` is the newest held note; `heldNotes(ch, hz, max)` the newest max, oldest first. Releasing
  the newest note falls back to an older held one (before: Speek went silent).
- Speek appends GLIDE (pct, 0 none, else 5 ms..2 s via `glideSeconds`) and POLY (1..8; 0 in old files
  clamps to 1). EXCITE NOTE: `speechchip::voices()` once a block keeps a voice on its note while held,
  gives a new note the nearest free voice (by its last pitch) and slides it there (three time
  constants over GLIDE). One pulse train per voice into the one lattice, scaled by 1/sqrt(voices).
  Voice state lives at the end of the chip's Memory (in the slot's delay line).
- Comb and WaveFilter append GLIDE: `State::glideHz` slides to `noteHz` (`glideTo`, per block).
  WaveFilter re-prepares its peaks only while sliding.

## Filter and Ring Mod follow a MIDI note (1.1.75)

- Filter and Ring Mod append CH (OFF / 1-16) and GLIDE. With CH set and a note held, `noteRelativeHz`
  gives the note's pitch (sliding over GLIDE via `State::glideHz`) moved by CUTOFF / FREQ in semitones
  (64: on the note); before the first note the setting is Hz as before. Ring Mod ignores CH with a
  sidechain SOURCE.
- `insertfx::noteRelativeParam(slot)` names the setting shown as semitones; masterInserts.cpp shows it
  as NOTE / "+7 st" instead of formatValue's % or Hz.

## Comb POLY, renames, Bit Crush CH, Wilter POLY (1.1.76-1.1.78)

- Comb POLY (1.1.76): with CH and POLY > 1, `runCombPoly`: voice 1 on the slot's delay line, voices 2-8
  in a `CombBank` from insertChannels' pool (`kCombPolyPool` 4, `combBanks` in EXTERNAL_RAM; mtStructs.h
  SAMPLE_MEMORY_SIZE gives up 232 KB for it). `takeCombBank` (audio side, before run) takes one lazily;
  setSlot gives it back when the slot stops being a Comb; `reset()` keeps `State::comb`. None free:
  mono. Voices as Speek's; a let-go voice's input fades out (10 ms) and it rings out, then sleeps.
- Renames (1.1.77): WaveFilter -> Wilter (WILT), Noise Gate -> Gate (GATE), Gater -> Choppr (CHOP).
  Only the display names in kDescs; enums, files and anim ids keep the old names.
- Bit Crush (1.1.78) gets a param enum (`CrushParam`) and appends CH and GLIDE. With CH, a phase
  accumulator (`State::env`) resamples at `noteRelativeHz(..., zero 1)`: RATE semitones above the note.
  `noteRelativeParam(slot, &zero)` tells the Inserts page which value is NOTE.
- Wilter POLY (1.1.78): `runWilterPoly`: the 32 peaks shared, voice v at peaks v*per.., per =
  min(HARMS, 32/POLY), set again each block by `wavePeaks` (the old prepare, split out). Voice state
  (`WilterVoices`) after the peaks' filter states in the delay line; `polyLast` makes the one-note path
  set its peaks again after polyphonic playing.

## Choppr CH, Shifter hard-tune, Loopr (1.1.79)

- `notebus::newestPress(ch)`: the press count of the newest held note (0: none); a change is a new note.
- Choppr appends CH after its hidden BITS pair. `shownParams` is now count - 2 for it, and
  `shownParam(type, i)` / `shownIndex(type, param)` map the Inserts page's places to parameters
  (masterInserts: punchTargets, paramAt, the macro target stepping). With CH, `runGate` counts its own
  rows from the last press (`State::hold[0]`, `State::count` the press) so pattern jumps don't move it;
  closed while nothing is held.
- Shifter appends CH and GLIDE. `shifter::Params::targetHz` (the glided note, `noteRelativeHz` with
  setting 0, zero 0): while voiced the ratio is 2^(PITCH/12) * target * period / fs, clamped to 1/4..4,
  kept in `Memory::tuned` through unvoiced stretches. `noteRelativeParam` shows PITCH as NOTE/+N st.
- Loopr (kLoopr, appended to Type): buffers from insertChannels' pool (`kLooprPool` 2, `loopBuffers`
  4 s stereo int16 each in EXTERNAL_RAM; SAMPLE_MEMORY_SIZE gives up 1380 KB). Taken in setSlot with the
  audio off (refused past two: `kSetSlotNoLoopr`, popup "No more Looprs"), released when the slot stops
  being a Loopr; `reset()` keeps `State::loop`. Not cleared: `LooprRun::filled` makes anything it
  didn't record itself read as silence. Run state (`LooprRun`) on the slot's delay line. PLAY captures
  the last LENGTH rows (`songclock::rowsPerSample`); recording pauses while the loop sounds (and its
  5 ms fade out). Seam: the last 5 ms crossfade into the frames before the start. TAPE: one head at the
  speed; KEEP: two 40 ms grain heads half a grain apart (smoothstep windows sum to 1) around the loop's
  own clock. RETRIG ducks 2 ms around the jump. Default macro: PLAY.
- `insertfx::keepsAwake(ch)`: a channel with a Loopr never sleeps (effect_insert, synth_PolySynth), so
  it records silence and plays with no input. setSlot also wakes the channel.
- Manual: new audio `shiftertune` (replaces `shifter`) and `loopr` (`renderMelody` in render.cpp),
  `docs/img/anim/loopr.gif` (docs_gifs.py flips PLAY at 2 s for it).

## Choppr step lengths, Shifter POLY, Loopr notes and lengths (1.1.80)

- Choppr: each step has a length code (0 one step, 1 a quarter, 2 a half, 3 two), 2 bits a step:
  steps 1-8 in the new hidden `kGateLens`, 9-12 and 13-16 in the top bytes of `kGateBitsLo` / `Hi`
  (their ranges now the whole int16; `gateMask` still reads the low bytes, old files have 0 on top).
  `gateStepLength` / `setGateStepLength`. ON/OFF became STEP LEN (OFF, 1/4, 1/2, 1, 2; masterInserts
  `gateStepValue` / `setGateStep`, which keeps the top bytes). WIDTH goes to 508 (400%, `pctMax`):
  `gateTarget` looks back over the steps a gate can reach, so a long one ties into the next ones until a
  later on step takes over. shownParams is count - 3 (BITS LEN hidden too). The animation decodes the
  bits from the normalised value (x 65535 - 32768).
- Shifter POLY (1..3): `shifter::Memory` has a `Voice` each (grains, countdown, markBack, tuned, hz,
  target, gain, on) sharing the ring and tracker; `allocate` as Speek/Comb (a held note keeps its
  voice; none held: the last stay; no note yet: voice 0 plain). Glide is in the shifter now
  (`Params::glide`, `notesHz`, `noteCount`, `follow`); level 1/sqrt(voices), 10 ms ramps.
- Loopr: with CH a held note plays it (as PLAY) and letting go stops it; RETRIG on a new note over a
  held one. LENGTH has 14 values (triplets, dotted; `kLooprRows` in rows, fractions allowed) and is
  followed while playing: shorter keeps the start, longer than the recording before `LooprRun::end`
  moves the start back.
- 1.1.81: Loopr records from the press. PLAY (or a note with CH) sets `start` to the write position and
  records on (`taken`) until it has `length`, playing from the start meanwhile; when off it records into
  the ring as before (the frames before a start are the seam's). TAPE keeps `ideal`, where the whole loop
  would be (the sum of the speed, mod length); ahead of the recording it plays `ideal mod chunk`, the
  longest halving of length that is recorded, with 2 ms fades at the chunk's ends (`rolling`, then
  `ramp` back in): rolls in time, in step once the recording catches up (+12: halfway). KEEP's clock runs
  with the recording; while recording, a head faster than 1x starts back by G x (speed - 1) and reads
  nothing past the newest frame. A longer LENGTH while playing records on from where it stopped.
- 1.1.82: Global Mixer 3/3's Source column draws `cSourceIcons` (libs/NewDisplay/sourceIcons.cpp,
  `controlIdSourceIcons`): a minijack over a microphone in FT812 shapes, the one in use boxed (value:
  `mtConfig.common.lineInSource`). Created last in cMasterParams' controls; shown and its value set in
  `resizeBarControl(mixerDelayReverb)`, hidden for the other modes. controlsCount 80 -> 84.
- 1.1.82: Loopr's KEEP is shown as SHIFT. While it records, its grains start `shiftLatency` (a grain x
  max(1, speed)) behind the loop's clock, reading before the start at first (`loopFrame` on the raw
  ring position), so the trigger has no gap; once the loop is whole each new grain anchors at the
  clock, so the second pass is in sync (the windows crossfade the late grains out).

## Slice fades, crossfade and fit; BPM Repitch and Stretch (1.1.83)

- Storage: `strInstrument::slicePlayThru` is now a bitfield byte: bit 0 Play Thru (as saved before),
  `sliceFade` (3 bits) and `sliceFit` (3 bits); the other bits were always 0 in old files, and the
  struct is still 372 bytes. Values and names in libs/Audio/sliceShape.h. The Sample Playback slice
  page 2 shows them as **End** (place 3: Cut, Play Thru, P-fit 16th..4th, Rev 16th..4th, one list over
  Play Thru and the fit, `sliceshape::endOf`) and **Fade** (place 4).
- Audio (play_memory_slice.cpp): `setupSliceShape` at the end of playSlice/playBeatSlice;
  `updateSlice`/`updateBeatSlice` go through `updateSliceShaped`, which gains the block after the read:
  fade in from the start, fade out over the output samples left (end point at the played pitch, or
  the fit's `total`). Fit pitch scales `pitchControl` around `updateSingleShot` (a glide's steps stay
  unscaled). Fit loop reads with its own `SliceRead` (Q16, ping-pong) when not streamed; a streamed
  sample stops at `total`. The grid is `songclock::rowsPerSample()` at the start.
- Crossfade: `envelopeNoteOn`/`envelopeNoteOnForPrev` call `crossfadeSlice` when `sliceCrossfades`
  (slice mode, fade on, playing, not streamed): the old read goes to one of 2 `sliceTail`s at the
  envelope's level x the fade gain, falling to 0 over the fade out; the new note starts at once (no
  forced release). `mixSliceTails` is called before each transmit in envelopeUpdate (and in the idle
  path while a tail runs). Tails are dropped while the instrument is blocked (loading).
- Sample editor: `mtEffectBpm` (effector/mtEffectBpm.cpp), two entries before Modular
  (`editorEffectBpmRepitch`, `editorEffectBpmStretch`, kBuiltInEffectsCount 17 -> 19). In BPM 0 =
  `guessBpm` (power-of-two bars in 4/4 into 85-170), Out BPM 0 = the project tempo. Repitch is linear
  interpolation; Stretch is the Timestretch SOLA with a 1/16 at the in tempo as granule. The effector
  files are CRLF.

## Fades for all sample modes, Fades page (1.1.89)

- Storage: fade in/out steps (0..30 into `sliceshape::kFadeMs`, Off/1 ms..2 s) in the unused
  `strInstrument::name[0]`/`name[1]`, with `name[2] == 'F'` as the magic (`name[3]` is upstream's
  stream flag). Without the magic, the 1.1.83-88 `sliceFade` preset maps through `kLegacyIn/Out`;
  `setFades` clears `sliceFade`. New instruments are zeroed, so fades are off. No layout change.
- Audio: `setupSliceShape` also runs in playSingleShot/playLoopForward (the loop-forward entry covers
  backward/pingpong). Single shot goes through `updateSliceShaped`; loops through
  `shapeLoopBlock(updateLoopX())`, fade in only (`SliceShape::endless`). The crossfade tail works in
  every `hasFades` mode (needs fade out > 0), flipping direction for a loop moving backwards.
  Previews (`playForPrev`) set `sliceShape.on = false`. Granular and wavetable: no fades.
- UI: `cSamplePlayback::fadePage`. One shot/loops: label 0 Preview -> More (2 dots), Fades page =
  places 1 Fade In, 2 Fade Out, 5 Zoom. Slices: More cycles page 1 -> page 2 (End/Fade removed) ->
  Fades page (0 End, 1 Fade In, 2 Fade Out, 4 Zoom). Input intercepts at the top of the handlers
  (`fadePageButton/Change/Move`); Play Mode (6) falls through. Reset on a play mode change.
- Display: `strTrackerPoints::fadeRamp[2]` (x in 0..599, gain 0..1000), drawn first in
  `cPoints::update` (CRLF files). `pointsType == kPointsFadesOnly` (slice modes) draws only the
  ramps; the points control is shown over the slice markers. `processFadeMarks` places them at
  native pitch (ms x 44.1), clipped to the zoom.

## Freeze Inst / Freeze Track (1.1.84)

- On the Render Selection naming screen: buttons 2/3 = Freeze Inst / Freeze Track, then 2/3 = One Shot / Beat
  Slice, 5 = Back (`showFreezeChoice`, `startFreeze`, `endFreezeRender`, `finishFreeze` in fPatternEdit.cpp).
- The render is the ordinary selection render (`exportPatternSelection`), but `exporter.setFreezeTracks(mask)`
  makes `handleStem(stem_master)` replace each master block with the sum of the selected tracks' export queues
  (`mixFreezeTracks`; tapped at the voice's panning amp, so post insert, post instrument volume/pan). The mask
  is cleared in `callBackExternalSettings`.
- `freezeRenderFaderBypass` (mtAudioEngine) makes `modVolume` leave out the track fader and dry mix during the
  render, since the frozen note plays through them again.
- Freeze Inst bypasses the selected tracks' active insert slots in `insertfx` only (not in `mtInsertSlots`) for
  the render; `endFreezeRender` restores them from `mtInsertSlots` (also on error). Freeze Track bypasses the
  first track's slots for good via `engine.setInsertSlot` (setProjectStructChanged).
- Load goes through the existing Render & Load path (`isLoadAfterSave`); `update()` catches
  `fmImportSamplesEnd` with `freezeMode` set and calls `finishFreeze` instead of switching to Sample Load.
- `finishFreeze`: storePatternUndoRevision, volume 63 with headroom on (undoes the second halving) else 50,
  sends copied only when all the selection's sounds agree (sample instruments' reverbSend/delaySend, synth
  parts' mtProject.values.synthPart[p].reverbSend/delaySend, both 0-100), else none + popup (freezeSendsLost), Beat Slice slices at rows with a note on any selected track
  (`slices[i] = row * MAX_16BIT / rows`), clears all selected steps, writes note 60 (one shot) or
  FIRST_BEAT_SLICE_NOTE + i on the first track.
- Synths don't play in the track's AudioVoice but in SynthVoice parts: the freeze mask is uint16, bits 0-7 the
  track voices, 8-10 (`kFreezeSynthBit`) the synth parts (stem_synth_1..3) of synth notes in the selection;
  Freeze Inst also bypasses those parts' inserts (insertfx kSynth0+i) for the render. (1.1.84 captured only
  the track voices, so synth-only freezes were silent.)
- Projects were already self-contained (instruments/*.pti carry the audio, streamed ones too), so no
  "collect and save" was needed.

## Synth tester in the browser (tools/synthtest)

- `tools/synthtest/run.sh ENGINE.c|.cpp` runs psyn-omm (github.com/emanlapponi/psyn-omm): compiles
  the engine natively against this repo's `synth-plugin-sdk/` (PSYN_SDK) and serves a page on
  127.0.0.1 with a keybed, scope and every parameter. psyn-omm has no license, so it is not vendored:
  the script clones it into the git-ignored `tools/synthtest/psyn-omm/` at a pinned commit.
- Checked 2026-12-16: simple_sine.c, chip.cpp and oxide.cpp compile; CHIP shows 25 params in 5 tabs.
  Not supported there: macros, sample slots (so OXIDE is silent), randomize, pitch bend. Its
  `--port` option is ignored (always a free port); the URL is printed at start.

## LFO top rate 50 Hz; PLUCK synth plugin (1.1.91)

- `lfo::kRateMax` 127 -> 147 on the same curve (`hz` clamped to 50 Hz): 0..127 means what it did, so
  saved insert/punch/TwinBand rates are unchanged. `punch::kLfoRateMax` is the punch-in LFO's range
  (UI step, bar, macro target range, PunchFile clamp); kTimeMax stays 127 for the times. The insert
  LFOs advance once a 128-sample block, so above ~40 Hz their steps can be heard.
- `synth-plugin-sdk/engines/pluck.cpp` -> PLUCK.psyn (dynamic type id, stereo, 6/8 voices). Two
  Karplus-Strong strings a voice (2048-float lines), exact tuning (`String::tune` takes the low
  pass's and the two all-passes' phase lag at f0 off the line), damping cutoff = f0 x 4..128
  harmonics (loop gain must stay < 1 at DC, so heavy damping shortens high notes), excitation
  written into the last period (shared static scratch), Bow feeds noise at the loop's loss rate,
  3 band-pass body, DC blockers, sleeps after 8 quiet blocks. renderGraph = one period of string 1
  (the firmware does not draw graphs yet).
- Test off the device: `tools/synthtest/run.sh synth-plugin-sdk/engines/pluck.cpp`.

## README

- README.md starts with a CE-CC summary of the manual (main features list, compatibility) linking to
  https://captaincredible.com/TrackerCECC/ and its sections; upstream readme follows under "Upstream:".
  Keep it in step with the manual's features list. It links to the page, not a versioned zip, so a release
  needs no README change.

## QoL batch A (1.1.92)

- Loopr LENGTH: 1/128 and 1/64 put before 1/32, NOTE last (`kLooprLengthNote` 16). Saved slots are
  moved up 2 on load unless the file says it is new: the inserts header's `reserved` byte and a punch
  slot's `spare[0]` are written 1 (`kLengthsMark`). Older firmware doesn't check either byte, so it
  still loads 1.1.92 files (its Loopr lengths read 2 longer). No file version bump: a bump would make
  older firmware refuse the whole inserts file.
- NOTE: the loop is one period of the note held on CH (`kFs / glideHz`, GLIDE slides it), the last
  one's after release, 1/16 before any. `LooprRun::span` is the loop length as a float (pitch-exact);
  `length` its ceiling for the recording count. The seam fade is min(220, span/4). In NOTE the note
  does not re-pitch the loop; PITCH/FINE still do.
- Comb FEEDBK+ (param 8, 0 = as before): top feedback 1 - 0.03 * 2^(-5.9 x), 0.97 .. 0.9995; wet level
  stops dropping past 0.97 (`combLevel`). Impulse ring time 0.33 s -> 2 s (64) -> 5.6 s (100) -> >8 s.
- Wilter FEEDBK (param 11, 0 = as before): the peaks' raw sum, soft clipped, fed back to their input
  a sample later (`e.fb[ch]`), 1 - 2^(-5.64 x) (0 .. 0.98); level x (1 - fb)^0.45 (a drum loop comes
  out ~3 dB louder at the top). Ring 0.21 s -> 1.5 s (64) -> 4.5 s (100) -> >8 s.
- Mini +10/-10: `mtInterface.miniBigStep` is true while their encoder value is handled;
  `stepPowerOfTwo` (interface.h) steps pattern length (1..128) and No of Slices (1..48, 48 the top).
- Inserts grid: `strInsertsOverview::group[row]` draws G1/G2 right of the row name in the group's
  colour (`kColorGroup1`, +1); the G1/G2 rows' names use the same colours.
- Native check: a copy of tools/audiosim/render.cpp with its own main (scratch); build with
  render.py's `build()` (set `render.HERE` to the copy's folder).

## QoL batch B (1.1.93)

- Auto slice (`core/source/mtSliceDetector.cpp`, rewritten): 256-frame hops, level in dB of the sound
  and of its first difference (treble weighted); onset = rise over the louder of the hops 2 and 3 back,
  max of the two bands; a hit is >= threshold (9 dB at sensitivity 0 .. 2 dB at 100), a local max of
  the onset curve, above -55 dBFS, at least minGap (70 .. 30 ms) after the last. The slice start is
  found on the band that fired: after the quietest 32-frame envelope before the peak, the first frame
  a quarter of the way up, then 2 ms back to a zero crossing. A slice at 0 only if there was sound
  before the first hit. Left channel only (as before). 48 hops per update() call. measureBuffer is
  gone, so initscan reports 0 SDRAM initialiser refs (was 1).
- Native check: tools-less; a test main reading WAVs + a stub mtStructs.h (MAX_16BIT,
  MAX_SLICE_NUMBER) compiled with the detector copied next to it. The audiosim drums (34 hits) were all
  found within 3 ms before the attack; the bass line's 32 notes likewise.
- Sensitivity: `mtConfig.common.autoSliceSensitivity` (appended, 50 default), on slice page 2 place 3
  (label[3], encoder/up/down, Delete = 50). Left/Right on that page now go 2 <-> 3 <-> 6.
- Import crop screen: `drawSampleWaveform(path, lower, upper, from, to)` draws only that part of the
  file (0..MAX_16BIT); each column seeks its own frame (fixes a stereo drift where columns advanced
  step-1 frames). `importZoom` 1..32 (button 3 cycles), the view centred on the selected point;
  `importZoomRedraw` keeps the screen when the redraw ends. Encoder steps are a column of the view.
  Up = Double, Down = Half (End from Start); Left/Right = Start/End.
- Fill step "Slices" (`Sequencer::fillStepSlices`, `fillSlices`): the selected instrument's slices from
  the selection's top on the loop's own 16th grid at Loop BPM (1.1.94; was the song's step period,
  which squeezed or stretched the loop by the tempo ratio). Loop BPM is the popup's From field
  (`fillSlicesBpm10`, guessed by mtEffectBpm::guessBpm per instrument; places 2, 3, 5 skipped); Micro (density 0/1) puts the note on its
  step (a hit within 1.5/48 before a step snaps onto it: micromove only delays) and micromove v with map(v+1,0,100,1,48) ticks (48 a step). Beat Slice: note 24 + i;
  Slice: note 60 + Slice fx (a free fx slot, else the second). Selection steps emptied first; one
  step selected = to the pattern end.

## Visual synth editor, stage 1 (1.1.99)

- `core/interface/instrumentEditor/SynthVisualEditor.cpp` + `core/libs/NewDisplay/synthVisual.cpp`
  (`cSynthVisual`, one control for the whole screen, created last in `gInstrEdit.cpp`).
- Same mode as the classic editor (`mtInstEditModeSynthPatchEdit`); `visualPatchEdit` routes
  `showSynthPatchEditorScreen` / `setSynthPatchEditorScreenFunct`. Set at Edit Patch from
  `mtConfig.common.synthEditorClassic` (appended to common; 0 = visual).
- Pages = `layoutFlat` sections, 4 settings a screen; drawing picked by section/param names
  (envelope, filter, LFO, `voice_render_graph` waveform, else bars). Waveform route:
  `Instrument::renderGraph` (new virtual, last) -> `InstrumentImpl` -> `Synth::renderGraph`.
- State (`SynthVisualState`: saved-patch baseline, undo ring, compare stash) is heap, freed in
  `cleanPatchEditorResources` (so a file browser trip resets it); it is tied to the synth part.
- Shift+Macros opens the classic editor on the first macro (`visualMacrosOpen`); its Back returns.
- Stage 2 (plugin-declared pages/help/drawings) and stage 3 (Lock, animation) still to do.

## Live modulation in the visual synth editor, debug readout, Inserts CPU view (1.1.101)

- Modulation is worked out on the UI side (SynthVisualEditor.cpp, `SynthVisualMod`): `buildMod` reads every
  section on each `refreshSynthVisual`, finds envelopes (same name rules as the drawing), LFOs (section named
  lfo/vib with a rate), and routes: Src N / Dest N / Amt N matrices, a filter section's Env/LFO amounts, an LFO's
  own Dest enum. Times and rates come from the formatted value text ("120 ms", "2 Hz", "1/4"), else from the
  edit curve. Destinations are matched by words with synonyms (pitch~tune, shape~timbre) and the number.
- Notes: `Instrument::getNoteActivity(noteOns, held)` (InstrumentImpl counts note-ons; held = any voice with
  note sources). `synthVisualTick` polls it every 40 ms, runs one envelope per envelope (last note) and the
  LFOs, and refreshes the control only while something moves.
- `strSynthVisual::lfoCycles/lfoShapeValue` are shared by the drawing and the sim so the dot sits on the curve.
- Config: `mtConfig.common.synthEditorDebug` (readout: sim/ui/draw us, control bytes = its `ramSize`, fps)
  and `insertsCpuView`.
- CPU view: `core/libs/Audio/cpuMeter.*`. `AudioStream` has a `cpuTag` (insert ChannelId, 0xFF none, 0xFE
  self-timed); `update_all` times each object only while `cpumeter::enabled` (set by the Inserts page when
  the overview shows with the option on, cleared in `hideInsertsControls`). Slots are timed in
  `insertfx::processChannel`/`runSlot`; synth parts inside `PolySynth::update` (it is self-timed). Untagged
  objects (mixers, reverb, delay, output) are shown with Master.
