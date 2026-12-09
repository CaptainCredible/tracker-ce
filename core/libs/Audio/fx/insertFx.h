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
    kScSend,   // adds the channel to a sidechain bus (fx/sidechain), passes it on unchanged
    kVocoder,  // the channel's sound (the modulator) shapes a sidechain bus's (the carrier)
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
    kFormatLfoHz, // CE-CC: 0..127 is lfo::hz, 0.05..20 Hz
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

struct Biquad
{
    float b0, b1, b2, a1, a2;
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
};
static_assert(cassette::kTapeLength == kDelayLength, "the cassette's tape is the slot's delay line");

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
inline bool isDynamics(Type type) { return type == kComp || type == kLimit || type == kGlue || type == kFet; }
// Effects that only the punch-in slots can hold (fx/punch), one of each at most.
inline bool isPunchOnly(Type type)
{
    return type == kAsplode || type == kTapeStop || type == kFadeToGrey || type == kAsplode2;
}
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
    kFilterParamCount
};
enum CombParam : uint8_t
{
    kCombType, // Comb+, Comb-
    kCombFreq,
    kCombFeedback,
    kCombDamp,
    kCombMix,
    kCombParamCount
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
