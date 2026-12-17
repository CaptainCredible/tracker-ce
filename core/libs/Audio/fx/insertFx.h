#ifndef LIBS_AUDIO_FX_INSERTFX_H_
#define LIBS_AUDIO_FX_INSERTFX_H_

// Insert effect kernels (openspec realtime-effects).

#include "platformFeatures.h"

#if FEATURE_REALTIME_FX

#include <cmath>
#include <cstdint>

#include "cassette.h"
#include "lfo.h"

namespace insertfx
{

// Stored in project files: append only, never reorder.
enum Type : uint8_t
{
    kOff,
    kEq3,
    kPq,
    kComp,
    kLimit,
    kGlue,
    kFet,
    kOverdrive,
    kDigital,
    kCrush,
    kTape,
    kTube,
    kTransformer,
    kConsole,
    kFlanger,
    kPhaser,
    kChorus,
    kSoftClip,
    kSaturate,
    kDiode,
    kExciter,
    kReverb, // runs in insertChannels (pooled), not in run()
    kCassette, // tape machine (fx/cassette), on the slot's delay line as its tape
    kAsplode,  // punch-in only: runs in fx/punch with its own engine, not in run()
    kTapeStop, // punch-in only: likewise
    kFadeToGrey, // punch-in only: likewise
    kFilter, // multimode: LP/HP/BP, 6/12/24 dB, clean (SVF), ladder or dirty
    kComb,   // feedback comb, + or -, on the slot's delay line
    kAsplode2, // punch-in only, on trial: Asplode looping from the press (fx/asplode2Engine)
    kTwinBand, // a high pass and a low pass per side, each cutoff swept by its own LFO
    kScSend,   // adds the channel to a sidechain bus (fx/sidechain), passes it on at DRY
    kVocoder,  // on ice (kVocoderEnabled): the channel's sound (the modulator) shapes a sidechain bus's
    kNoiseRect, // the wave's top half becomes noise shaped by it, the bottom half stays
    kDisperser, // a chain of all-pass filters: smears the phase, a hit becomes a chirp
    kGate,      // Gater: a 16-step pattern in time with the song (fx/songClock)
    kShifter,   // pitch and formant shifting (fx/shifter), on the slot's delay line
    kSpeechChip, // an LPC speech chip (fx/speechChip), on the slot's delay line ("Speek")
    kSmear,      // spectral blur and codec smudge (fx/smear, FFT), on the slot's delay line
    kWaveFilter, // a bank of resonant peaks at a note's harmonics, shaped by a scanned wavetable
    kRingMod,    // CE-CC 1.1.59: the sound times a carrier: a sine, triangle or square, or a sidechain bus
    kNoiseGate,  // CE-CC 1.1.69: closes below THRESH (or a sidechain bus's level), down to RANGE
    kLoopr,      // CE-CC 1.1.79: loops the last LENGTH that came in, at a pitch (a buffer from insertChannels' pool)
    kTypeCount
};

enum Family : uint8_t
{
    kFamilyOff,
    kFamilyEq,
    kFamilyDynamics,
    kFamilyDrive,
    kFamilyColour,
    kFamilyMotion,
    kFamilySpace,
    kFamilyCount
};

enum ParamFormat : uint8_t
{
    kFormatPercent, // 0..127 shown as a percentage
    kFormatInt,
    kFormatEnum,
    kFormatHz,    // CE-CC: 0..127 is 20 Hz..20 kHz, logarithmic (hzOf)
    kFormatLfoHz, // CE-CC: 0..lfo::kRateMax is lfo::hz, 0.05..50 Hz
};

// CE-CC: kFormatHz's frequency
inline float hzOf(float v)
{
    return 20.0f * std::exp2(v * (9.9657843f / 127.0f)); // 20 * 1000^(v/127)
}

constexpr int kParams = 16;
constexpr int kSlots = 3;
constexpr int kBiquads = 6;
constexpr int kDelayLength = 1024; // per channel, a power of two (23 ms)
constexpr int kFlangerLength = 512;

struct ParamDesc
{
    const char* label;
    ParamFormat format;
    int16_t min, max, def;
    const char* const* names; // kFormatEnum
    const char* unit;
};

struct Desc
{
    const char* name;
    const char* abbr; // 4 characters at most
    Family family;
    uint8_t count;
    ParamDesc p[kParams];
};

const Desc& describe(Type type);

struct Slot
{
    Type type;
    int16_t params[kParams];
};

// CE-CC 1.1.75: the setting that, with CH set, counts semitones from the followed note (64: on it):
// Filter's CUTOFF, Ring Mod's FREQ; 1.1.78: Bit Crush's RATE (1: on it, up only). kParams for none.
// zero: the setting's value that is on the note.
int noteRelativeParam(const Slot& slot, int* zero = nullptr);

struct Biquad
{
    float b0, b1, b2, a1, a2;
};

// CE-CC 1.1.76: a polyphonic Comb's voices 2..kCombVoices (voice 1 is the slot's delay line) and every
// voice's state. From a small pool (insertChannels), taken while a Comb with CH and POLY above 1 runs.
constexpr int kCombVoices = 8;
struct CombBank
{
    float line[kCombVoices - 1][2][kDelayLength];
    float lp[kCombVoices][2];
    float pitch[kCombVoices], target[kCombVoices]; // log2 Hz (pitch 0: never played)
    float feed[kCombVoices];                       // the input into the voice: 1 while its note is on
    uint8_t on[kCombVoices];                        // holds a note (still wanted)
    uint8_t asleep[kCombVoices];                    // let go and rung out: not run until a new note
    float gain;                                     // 1 / sqrt(voices on), smoothed
    bool ready;
};

struct State
{
    int16_t p[kParams]; // the parameters the coefficients were prepared for
    Type type;
    bool ready;
    Biquad q[kBiquads];
    float z[2][kBiquads][2];
    float env, env2, gain, lp[2], hp[2], ap[2][8], dc[2], hold[2], lfo, fb[2];
    float gainReductionDb; // for a meter
    uint32_t count, writeIdx;
    float* delay; // 2 x kDelayLength floats, owned by the caller
    float param[kParams];
    uint8_t reverb; // pool entry + 1, 0 for none (managed by insertChannels)
    cassette::Machine tape; // kCassette; its tape is the delay line
    lfo::Run twin[4];       // kTwinBand: its four LFOs (L HP, L LP, R HP, R LP)
    uint32_t twinSeed[4];
    float noteHz; // kComb, kWaveFilter following a MIDI channel: the last note's pitch (0: none yet)
    float glideHz; // CE-CC 1.1.74: and the pitch they are at, sliding to noteHz over GLIDE (0: none yet)
    CombBank* comb; // CE-CC 1.1.76: a polyphonic Comb's voices (insertChannels' pool), or null
    struct LoopBuffer* loop; // CE-CC 1.1.79: a Loopr's buffer (insertChannels' pool, taken in setSlot), or null
};
static_assert(cassette::kTapeLength == kDelayLength, "the cassette's tape is the slot's delay line");

// CE-CC 1.1.55: the parameter an insert slot's macro moves unless set otherwise (the Inserts page's
// MACRO; the pattern's Macro 1-3 fx drive it). kParams for none (Off).
uint8_t defaultMacro(Type type);

// The Reverb's parameters: SIZE, DAMP, PREDLY, DIFFUS, MIX, then (CE-CC) HOLD: OFF, ON (the input
// shut out and the tail kept going).
constexpr int kReverbHold = 5;

// kCassette's parameters, in order (the insert page shows four per page).
enum CassetteParam : uint8_t
{
    kCassetteDrive,
    kCassetteWow,
    kCassetteFlutter,
    kCassetteHiss,
    kCassetteDropout,
    kCassetteStereo,
    kCassetteLowCut,
    kCassetteHighCut,
    kCassetteMix,
    kCassetteParamCount
};

// CE-CC: the Vocoder is on ice: not in the picker, and a slot that holds one (from a file) passes the
// sound through. Its code is kept, behind CE_VOCODER in insertFx.cpp.
constexpr bool kVocoderEnabled = false;
inline bool isHidden(Type type) { return type == kVocoder && !kVocoderEnabled; }

// Sets the slot to the type's default parameters.
void setDefaults(Slot& slot, Type type);

// Clears the state for a fresh start. delay keeps pointing at the caller's line.
void reset(State& state);

// One block through one effect, in place (r may be null for mono).
void run(State& state, const Slot& slot, float* l, float* r, uint32_t n);

// For the UI: an EQ slot's frequency response in dB at hz (computed from the slot's parameters,
// so it is right while the channel sleeps). 0 for other types.
float responseDb(const Slot& slot, float hz);
inline bool isEq(Type type) { return type == kEq3 || type == kPq; }
inline bool isDynamics(Type type)
{
    return type == kComp || type == kLimit || type == kGlue || type == kFet || type == kNoiseGate;
}
// Effects that run on fx/punch's engines (one recording each), so one of each at most, punch-in
// and insert slots together. CE-CC 1.1.55: Asplode, Asplode2 and Grey go in insert slots too
// (punch::runInsert); only Tape stop stays punch-in only.
inline bool isPunchEngine(Type type)
{
    return type == kAsplode || type == kTapeStop || type == kFadeToGrey || type == kAsplode2;
}
inline bool isPunchOnly(Type type) { return type == kTapeStop; }
// Punch-only effects that count as one for the one-of-each rule: the two Asplodes share a ring.
inline Type punchKind(Type type) { return type == kAsplode2 ? kAsplode : type; }

// Asplode's and Tape stop's parameters, in order.
enum AsplodeParam : uint8_t
{
    kAsplodeLevel,
    kAsplodeSpread,
    kAsplodeTime,
    kAsplodeStart,
    kAsplodeCrossfade,
    kAsplodePitch,
    kAsplodeParamCount
};
enum Asplode2Param : uint8_t
{
    kAsplode2Level,
    kAsplode2Spread,
    kAsplode2Time,
    kAsplode2Length,
    kAsplode2Crossfade,
    kAsplode2Pitch,
    kAsplode2Drift,
    kAsplode2ParamCount
};
// kTwinBand's parameters: the left side's ranges, the right side's, the four LFO rates, then the rest
// (four to a page). Each cutoff sweeps between its MIN and MAX; a side's high pass and low pass swap
// if they cross, so the band is never empty.
enum TwinBandParam : uint8_t
{
    kTwinLhpMin,
    kTwinLhpMax,
    kTwinLlpMin,
    kTwinLlpMax,
    kTwinRhpMin,
    kTwinRhpMax,
    kTwinRlpMin,
    kTwinRlpMax,
    kTwinLhpRate,
    kTwinLlpRate,
    kTwinRhpRate,
    kTwinRlpRate,
    kTwinShape, // SINE, TRI, RANDOM (a smooth one)
    kTwinPhase, // how far the right side's LFOs run ahead of the left's
    kTwinSlope, // 12 or 24 dB/oct
    kTwinMix,
    kTwinBandParamCount
};
// The compressors' last parameter: OFF, or the sidechain bus their detector listens to.
constexpr int kCompSidechain = 7, kLimitSidechain = 3, kGlueSidechain = 6, kFetSidechain = 5;
enum ScSendParam : uint8_t
{
    kScSendBus, // SC1, SC2, SC3
    kScSendLevel,
    kScSendDry, // dB the channel passes on at (0: as it is, as in files from before it; -60: none)
    kScSendParamCount
};
enum VocoderParam : uint8_t
{
    kVocoderCarrier,  // SC1, SC2, SC3
    kVocoderAttack,
    kVocoderRelease,
    kVocoderFormant,  // semitones the carrier's bands sit from the modulator's
    kVocoderWidth,    // the bands' width (narrow .. wide)
    kVocoderSibilant, // the modulator's highs let through, for S and T
    kVocoderGain,
    kVocoderMix,
    kVocoderParamCount
};
constexpr int kVocoderBands = 16;
enum NoiseRectParam : uint8_t
{
    kNoiseRectAmount,    // the top half: as it was (0) .. all noise (127)
    kNoiseRectThreshold, // where the top half starts (0: at 0)
    kNoiseRectTone,      // the noise's colour: dark .. bright
    kNoiseRectLevel,
    kNoiseRectMix,
    kNoiseRectParamCount
};
enum DisperserParam : uint8_t
{
    kDisperserStages, // 2nd-order all-passes in a row
    kDisperserFreq,   // their centre
    kDisperserSpread, // how far apart the stages' frequencies are (0: all at FREQ, the sharpest chirp)
    kDisperserPinch,  // their Q
    kDisperserMix,
    kDisperserParamCount
};
constexpr int kDisperserMaxStages = 96;
enum GateParam : uint8_t
{
    kGatePattern, // one of the preset patterns (insertFx.cpp kGatePatterns)
    kGateRate,    // a step: 1/32, 1/16 (a row), 1/8, 1/4
    kGateLength,  // the steps the pattern loops over
    kGateWidth,   // how much of an on step is open (CE-CC 1.1.80: up to 4 steps, tying them)
    kGateAttack,
    kGateRelease,
    kGateDepth,   // how far a closed step goes down
    kGateAccent,  // the level of the on steps off the beat (127: as loud as those on it)
    kGateSwing,   // every second step late
    kGateShift,   // the right side's pattern this many steps on (stereo)
    kGateStep,    // the CUSTOM pattern's step ON/OFF shows and sets (1..16)
    kGateStepOn,  // that step: OFF, ON (shown from the pattern; setting it makes the pattern CUSTOM);
                  // CE-CC 1.1.80: OFF, 1/4, 1/2, 1, 2: its length in steps (STEP LEN)
    kGateBitsLo,  // the CUSTOM pattern, steps 1-8 (a bit each), not shown on the page; CE-CC 1.1.80:
                  // its top byte steps 9-12's lengths (gateStepLength)
    kGateBitsHi,  // steps 9-16; its top byte steps 13-16's lengths
    kGateChannel, // CE-CC 1.1.79: OFF, or the MIDI channel whose held notes open it (the pattern from
                  // step 1 at each new note); shown after ON/OFF
    kGateLens,    // CE-CC 1.1.80: steps 1-8's lengths, 2 bits each (gateStepLength), not shown
    kGateParamCount
};
constexpr int kGateCustom = 12; // PATTERN's last entry
enum ShifterParam : uint8_t
{
    kShifterPitch,   // semitones
    kShifterFine,    // cents
    kShifterFormant, // semitones the formants move (from the pitch's when locked)
    kShifterLock,    // OFF, ON: the formants move with the pitch
    kShifterSloppy,  // the tracking slips: octave jumps, uneven grains
    kShifterMix,
    kShifterTrack,   // FAST, BETTER (steadier on mixes and basses, a little more CPU)
    kShifterChannel, // CE-CC 1.1.79: OFF, or the MIDI channel whose held note the voice is tuned to
                     // (hard-tune; PITCH then semitones from it: 0 on the note)
    kShifterGlide,   // CE-CC 1.1.79: with CH: a new note slides from the last, 0 (none) .. 2 s
    kShifterPoly,    // CE-CC 1.1.80: with CH: how many held notes, 1..3, each a voice of its own
    kShifterParamCount
};
enum SpeechChipParam : uint8_t
{
    kSpeechExcite, // TRACK (buzz at the input's pitch, noise when it has none), BUZZ (at TUNE), NOISE,
                   // NOTE (1.1.57: at the note held on MIDI channel CH)
    kSpeechTune,   // semitones: moves the tracked pitch; BUZZ's from 110 Hz
    kSpeechRate,   // frames a second, 10..200
    kSpeechBits,   // the coefficients' resolution
    kSpeechOrder,  // the filter's order
    kSpeechSr,     // the chip's sample rate: 7k, 11k, 22k
    kSpeechTone,   // the output's low pass
    kSpeechLevel,
    kSpeechMix,
    kSpeechChannel, // CE-CC 1.1.57: EXCITE NOTE's MIDI channel, 1..16
    kSpeechGlide,   // CE-CC 1.1.74: EXCITE NOTE: a new note slides from the last, 0 (none) .. 2 s
    kSpeechPoly,    // CE-CC 1.1.74: EXCITE NOTE: how many held notes buzz at once, 1..8 (0 in old files: 1)
    kSpeechParamCount
};
enum SmearParam : uint8_t
{
    kSmearQuality, // hi-fi .. smudged: bands, level steps, quiet bins dropped, the top cut
    kSmearAmount,  // SMEAR: how long the levels take to follow
    kSmearDiffuse, // the phases scattered
    kSmearLow,     // the range it works on; outside it passes untouched
    kSmearHigh,
    kSmearMix,
    kSmearHold,    // OFF, ON: the spectrum frozen as it is, sounding on with new phases each frame
    kSmearParamCount
};
enum WaveFilterParam : uint8_t
{
    kWaveTable,   // SAW, PWM, VOWEL, SYNC, ODDEVEN, COMB
    kWaveScan,    // through the table's frames
    kWaveFreq,    // the note the peaks are harmonics of
    kWaveHarms,   // how many peaks
    kWaveReso,    // their sharpness
    kWaveStretch, // the harmonics pulled apart (+) or together (-), bell-like
    kWaveLevel,
    kWaveMix,
    kWaveChannel, // CE-CC 1.1.68: OFF, or the MIDI channel whose held note sets FREQ (fx/noteBus)
    kWaveGlide,   // CE-CC 1.1.74: with CH: a new note slides from the last, 0 (none) .. 2 s
    kWavePoly,    // CE-CC 1.1.78: with CH: how many held notes at once, 1..8, sharing the 32 peaks
    kWaveFeedback, // CE-CC 1.1.92: the output back into the input, sharpening the peaks (0: none)
    kWaveFilterParamCount
};
constexpr int kWaveMaxHarms = 32;
constexpr int kWaveMaxVoices = 8; // CE-CC 1.1.78: POLY
enum RingModParam : uint8_t
{
    kRingSource, // SINE, TRI, SQUARE, then SC1-SC3 (the bus's sound is the carrier)
    kRingFreq,   // the internal carrier's frequency
    kRingSpread, // the right side's carrier up to half an octave higher (internal carriers)
    kRingLevel,
    kRingMix,
    kRingChannel, // CE-CC 1.1.75: OFF, or the MIDI channel whose held note the internal carrier plays
                  // (FREQ then semitones from it: 64 on the note)
    kRingGlide,   // CE-CC 1.1.75: with CH: a new note slides from the last, 0 (none) .. 2 s
    kRingParamCount
};
constexpr int kRingSources = 6;
enum NoiseGateParam : uint8_t
{
    kNGateThresh,  // opens above it, closes 6 dB under it
    kNGateRange,   // how far it closes: -80 dB is silence
    kNGateAttack,
    kNGateHold,    // stays open this long after the level falls
    kNGateRelease,
    kNGateSidechain, // OFF, SC1-SC3: a bus's level opens it
    kNoiseGateParamCount
};
// The Gater's pattern (a bit a step) from its parameters: a preset's, or the custom one.
uint16_t gateMask(const int16_t* params);
uint16_t gatePresetMask(int pattern);

// CE-CC 1.1.80: step 0..15's length code: 0 one step (as in older files), 1 a quarter, 2 a half, 3 two.
int gateStepLength(const int16_t* params, int step);
void setGateStepLength(int16_t* params, int step, int code);
// STEP LEN's value (OFF, 1/4, 1/2, 1, 2) for a length code, and back
constexpr int kGateLenValue[] = { 3, 1, 2, 4 };
constexpr int kGateLenCode[] = { 0, 1, 2, 0, 3 }; // [value]: OFF's unused

// CE-CC: the parameters the Inserts page shows (and the LFOs and macros can move): the Gater keeps
// its custom pattern and lengths in three it doesn't show (1.1.79: CH, after the first two, is shown
// after ON/OFF).
inline int shownParams(Type type, int count) { return type == kGate ? count - 3 : count; }
// The shown parameter at place i (0 .. shownParams - 1), and a parameter's place (-1: not shown).
inline int shownParam(Type type, int i) { return type == kGate && i >= kGateBitsLo ? i + 2 : i; }
inline int shownIndex(Type type, int param)
{
    if (type != kGate || param < kGateBitsLo)
        return param;
    return param == kGateChannel ? param - 2 : -1;
}
// Bit Crush's parameters (CE-CC 1.1.78 named them, appending CH and GLIDE)
enum CrushParam : uint8_t
{
    kCrushBits,
    kCrushRate,    // hold each sample this many samples; with CH, semitones above the note (1: on it)
    kCrushMix,
    kCrushChannel, // CE-CC 1.1.78: OFF, or the MIDI channel whose held note sets the sample rate
    kCrushGlide,   // CE-CC 1.1.78: with CH: a new note slides from the last, 0 (none) .. 2 s
    kCrushParamCount
};
enum TapeStopParam : uint8_t
{
    kTapeStopTime,
    kTapeStopCurve,
    kTapeStopSpinUp,
    kTapeStopParamCount
};
enum FilterParam : uint8_t
{
    kFilterMode,    // LP, HP, BP
    kFilterSlope,   // 6, 12, 24 dB/oct
    kFilterFlavour, // Clean, Ladder, Dirty
    kFilterCutoff,
    kFilterReso,
    kFilterDrive,
    kFilterMix,
    kFilterChannel, // CE-CC 1.1.75: OFF, or the MIDI channel whose held note the cutoff follows (CUTOFF
                    // then semitones from it: 64 on the note)
    kFilterGlide,   // CE-CC 1.1.75: with CH: a new note slides from the last, 0 (none) .. 2 s
    kFilterParamCount
};
enum CombParam : uint8_t
{
    kCombType, // Comb+, Comb-
    kCombFreq,
    kCombFeedback,
    kCombDamp,
    kCombMix,
    kCombChannel, // CE-CC 1.1.68: OFF, or the MIDI channel whose held note sets FREQ (fx/noteBus)
    kCombGlide,   // CE-CC 1.1.74: with CH: a new note slides from the last, 0 (none) .. 2 s
    kCombPoly,    // CE-CC 1.1.76: with CH: how many held notes ring at once, 1..8 (0 in old files: 1)
    kCombFeedbackPlus, // CE-CC 1.1.92: FEEDBK+: FEEDBK's top raised from 0.97 toward 0.9995 (0: as before)
    kCombParamCount
};
// CE-CC 1.1.79: Loopr. PLAY ON loops the last LENGTH that came in while it was off (at the song's
// tempo); PITCH and FINE (and with CH the held note, 60 as recorded) play it higher or lower, sliding
// over GLIDE. TAPE: faster and higher together; SHIFT (1.1.82, was KEEP): the loop keeps its length (grains).
// 1.1.80: with CH a held note plays it too; LENGTH can change while it plays.
enum LooprParam : uint8_t
{
    kLooprPlay,   // OFF, ON
    kLooprLength, // 1/128 .. 2 bars, triplets and dotted between (insertFx.cpp kLooprRows), then NOTE
    kLooprPitch,  // semitones
    kLooprFine,   // cents
    kLooprGlide,  // pitch changes slide, 0 (none) .. 2 s
    kLooprMode,   // TAPE, SHIFT
    kLooprMix,
    kLooprChannel, // OFF, or the MIDI channel whose held note sets the pitch (MIDI note 60: as recorded)
    kLooprRetrig,  // OFF, ON: with CH, each new note plays the loop from its start
    kLooprParamCount
};
constexpr int kLooprLengthNote = 16; // LENGTH NOTE: the period of the note held on CH
constexpr int kLooprLengthsAdded = 2; // CE-CC 1.1.92: 1/128 and 1/64 put before 1/32 (older saves: +2)
constexpr int kLoopSeconds = 4;
constexpr int kLoopFrames = kLoopSeconds * 44118; // per buffer, stereo int16
struct LoopBuffer
{
    int16_t frame[kLoopFrames][2];
};

enum FadeToGreyParam : uint8_t
{
    kFadeToGreyAmount,
    kFadeToGreyTime, // a note length at the song's tempo
    kFadeToGreyFeedback,
    kFadeToGreyNarrow,
    kFadeToGreyFade,
    kFadeToGreyParamCount
};

} // namespace insertfx

#endif // FEATURE_REALTIME_FX
#endif // LIBS_AUDIO_FX_INSERTFX_H_
