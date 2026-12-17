#include "insertFx.h"
#include "sidechain.h"
#include "songClock.h"
#include "shifter.h"
#include "noteBus.h"
#include "speechChip.h"
#include "smear.h"

#if FEATURE_REALTIME_FX

#include <algorithm>
#include <cmath>
#include <cstring>

#include "PolySynth/sdk/SynthVoiceSDK.h"

#define CE_VOCODER 0 // the Vocoder's code, on ice (insertFx.h kVocoderEnabled)
static_assert(CE_VOCODER == insertfx::kVocoderEnabled, "the Vocoder: both on or both off");
static_assert(smear::kMemoryBytes == 2 * insertfx::kDelayLength * sizeof(float), "Smear lives on the delay line");
static_assert(shifter::kMemoryBytes == 2 * insertfx::kDelayLength * sizeof(float) &&
                speechchip::kMemoryBytes == 2 * insertfx::kDelayLength * sizeof(float),
              "the Shifter and the SpeechChip live on the slot's delay line");

namespace insertfx
{
namespace
{
constexpr float kFs = 44117.64706f; // AUDIO_SAMPLE_RATE_EXACT
constexpr float kTwoPi = 6.2831853f;

const char* const kGlueRatio[] = { "2:1", "4:1", "10:1" };
const char* const kGlueAttack[] = { "0.1ms", "0.3ms", "1ms", "3ms", "10ms", "30ms" };
const char* const kGlueRelease[] = { "0.1s", "0.2s", "0.4s", "0.8s", "1.2s", "AUTO" };
const char* const kFetRatio[] = { "4:1", "8:1", "12:1", "20:1", "ALL" };
const char* const kPhaserStages[] = { "4", "6", "8" };
const char* const kFadeToGreyTimes[] = { "1/16", "1/8", "1/8D", "1/4", "1/4D", "1/2" };
const char* const kFilterModes[] = { "LP", "HP", "BP" };
const char* const kFilterSlopes[] = { "6dB", "12dB", "24dB" };
const char* const kFilterFlavours[] = { "CLEAN", "LADDER", "DIRTY" };
const char* const kCombTypes[] = { "COMB+", "COMB-" };
const char* const kTwinShapes[] = { "SINE", "TRI", "RANDOM" };
const char* const kScBuses[] = { "SC1", "SC2", "SC3" };
const char* const kScInputs[] = { "OFF", "SC1", "SC2", "SC3" };
const char* const kTwinSlopes[] = { "12dB", "24dB" };
const char* const kGateRates[] = { "1/32", "1/16", "1/8", "1/4" };
constexpr float kGateRowsPerStep[] = { 0.5f, 1.0f, 2.0f, 4.0f };

// The Trance Gate's patterns: x an open step, . a closed one.
constexpr uint16_t gatePattern(const char* steps)
{
    uint16_t mask = 0;
    for (int i = 0; i < 16; i++)
        if (steps[i] == 'x')
            mask = static_cast<uint16_t>(mask | (1u << i));
    return mask;
}
const char* const kGatePatternNames[] = { "ALL",    "8THS",   "OFFBEAT", "TRANCE1", "TRANCE2", "GALLOP", "3-3-2",
                                          "STUTTER", "SPARSE", "BROKEN",  "SYNCO",   "ROLL",    "CUSTOM" };
const char* const kOffOn[] = { "OFF", "ON" };
const char* const kGateStepLens[] = { "OFF", "1/4", "1/2", "1", "2" }; // CE-CC 1.1.80: STEP LEN, in steps
constexpr float kGateLenSteps[] = { 1.0f, 0.25f, 0.5f, 2.0f };        // [length code]
// CE-CC 1.1.68: Comb's and WaveFilter's CH: OFF (FREQ) or the MIDI channel whose notes they follow
const char* const kNoteChannels[] = { "OFF", "1", "2",  "3",  "4",  "5",  "6",  "7",  "8",
                                      "9",   "10", "11", "12", "13", "14", "15", "16" };
const char* const kShifterTracks[] = { "FAST", "BETTER" };
// CE-CC 1.1.80: straight, triplet and dotted lengths, in rows (a row is a 1/16). 1.1.92: 1/128 and
// 1/64 before them (InsertsFile v6 and PunchFile v5 move older saves' LENGTH up 2), and NOTE last: the
// period of the note held on CH, so the loop plays at that pitch.
const char* const kLooprLengths[] = { "1/128", "1/64", "1/32", "1/24", "1/16", "1/12",  "1/8",    "1/6", "3/16",
                                      "1/4",   "1/3",  "3/8",  "1/2",  "3/4",  "1 BAR", "2 BARS", "NOTE" };
constexpr float kLooprRows[] = { 0.125f, 0.25f, 0.5f, 2.0f / 3.0f, 1.0f, 4.0f / 3.0f, 2.0f, 8.0f / 3.0f, 3.0f,
                                 4.0f, 16.0f / 3.0f, 6.0f, 8.0f, 12.0f, 16.0f, 32.0f };
static_assert(sizeof(kLooprLengths) / sizeof(kLooprLengths[0]) == sizeof(kLooprRows) / sizeof(kLooprRows[0]) + 1,
              "a length each, and NOTE");
static_assert(kLooprLengthNote == sizeof(kLooprRows) / sizeof(kLooprRows[0]), "NOTE after the timed lengths");
const char* const kLooprModes[] = { "TAPE", "SHIFT" }; // CE-CC 1.1.82: KEEP renamed SHIFT
const char* const kSpeechExcites[] = { "TRACK", "BUZZ", "NOISE", "NOTE" };
const char* const kSpeechRates[] = { "7k", "11k", "22k" };
const char* const kRingSourceNames[] = { "SINE", "TRI", "SQUARE", "SC1", "SC2", "SC3" };
const char* const kWaveTables[] = { "SAW", "PWM", "VOWEL", "SYNC", "ODDEVEN", "COMB" };
constexpr uint16_t kGatePatterns[] = {
    gatePattern("xxxxxxxxxxxxxxxx"), gatePattern("x.x.x.x.x.x.x.x."), gatePattern("..x...x...x...x."),
    gatePattern("xx.xx.x.xx.xx.x."), gatePattern("x.xxx.xx.xx.x.xx"), gatePattern("x.xxx.xxx.xxx.xx"),
    gatePattern("x..x..x.x..x..x."), gatePattern("xxxx....xx..x..."), gatePattern("x.....x.....x..."),
    gatePattern("x.x..x.x..x.x.x."), gatePattern(".x.x.x.x.x.x.x.x"), gatePattern("x...x...x...xxxx"),
};
constexpr int kGatePatternCount = sizeof(kGatePatterns) / sizeof(kGatePatterns[0]);
static_assert(sizeof(kGatePatternNames) / sizeof(kGatePatternNames[0]) == kGatePatternCount + 1,
              "a name each, and CUSTOM");
// literals in kDescs (tools/animsim reads them)
static_assert(kGatePatternCount == kGateCustom, "the Gater's PATTERN: the presets, then CUSTOM (12)");
static_assert(kDisperserMaxStages == 96, "the Disperser's STAGES goes up to 96");
static_assert(6 * kDisperserMaxStages <= 2 * kDelayLength, "the Disperser's coefficients and states fit the delay line");

constexpr ParamDesc pct(const char* l, int16_t d)
{
    return { l, kFormatPercent, 0, 127, d, nullptr, nullptr };
}
// CE-CC 1.1.80: a percentage that goes past 100% (127 is 100%)
constexpr ParamDesc pctMax(const char* l, int16_t hi, int16_t d)
{
    return { l, kFormatPercent, 0, hi, d, nullptr, nullptr };
}
constexpr ParamDesc num(const char* l, int16_t lo, int16_t hi, int16_t d, const char* unit = nullptr)
{
    return { l, kFormatInt, lo, hi, d, nullptr, unit };
}
constexpr ParamDesc hz(const char* l, int16_t d)
{
    return { l, kFormatHz, 0, 127, d, nullptr, nullptr };
}

constexpr ParamDesc lfoRate(const char* l, int16_t d)
{
    return { l, kFormatLfoHz, 0, lfo::kRateMax, d, nullptr, nullptr };
}

constexpr ParamDesc list(const char* l, int16_t hi, int16_t d, const char* const* names)
{
    return { l, kFormatEnum, 0, hi, d, names, nullptr };
}

// Same order as Type.
const Desc kDescs[kTypeCount] = {
    { "Off", "OFF", kFamilyOff, 0, {} },
    { "EQ 3", "EQ3", kFamilyEq, 7,
      { pct("LF FRQ", 40), num("LF GAIN", -15, 15, 0, "dB"), pct("MF FRQ", 64),
        num("MF GAIN", -15, 15, 0, "dB"), pct("MF Q", 50), pct("HF FRQ", 70),
        num("HF GAIN", -15, 15, 0, "dB") } },
    { "PEQ 4", "PEQ", kFamilyEq, 15,
      { pct("LF FRQ", 30), num("LF GAIN", -15, 15, 0, "dB"), pct("LF Q", 50), pct("LM FRQ", 55),
        num("LM GAIN", -15, 15, 0, "dB"), pct("LM Q", 50), pct("HM FRQ", 80),
        num("HM GAIN", -15, 15, 0, "dB"), pct("HM Q", 50), pct("HF FRQ", 90),
        num("HF GAIN", -15, 15, 0, "dB"), pct("HF Q", 50), pct("LOW CUT", 0), pct("HIGH CUT", 127),
        num("OUT", -12, 12, 0, "dB") } },
    // CE-CC: the compressors' last parameter, SIDECHAIN (OFF: 0, as in files from before it)
    { "Comp", "COMP", kFamilyDynamics, 8,
      { num("THRESH", -60, 0, -18, "dB"), pct("RATIO", 40), pct("ATTACK", 40), pct("RELEASE", 60),
        num("KNEE", 0, 24, 6, "dB"), num("MAKEUP", 0, 24, 0, "dB"), pct("MIX", 127),
        list("SIDECHN", 3, 0, kScInputs) } },
    { "Limiter", "LIM", kFamilyDynamics, 4,
      { num("CEILING", -24, 0, -1, "dB"), pct("RELEASE", 50), num("GAIN", 0, 24, 0, "dB"),
        list("SIDECHN", 3, 0, kScInputs) } },
    { "Glue Comp", "GLUE", kFamilyDynamics, 7,
      { num("THRESH", -30, 0, -12, "dB"), list("RATIO", 2, 1, kGlueRatio),
        list("ATTACK", 5, 3, kGlueAttack), list("RELEASE", 5, 5, kGlueRelease),
        num("MAKEUP", 0, 20, 0, "dB"), pct("MIX", 127), list("SIDECHN", 3, 0, kScInputs) } },
    { "FET Comp", "FET", kFamilyDynamics, 6,
      { pct("INPUT", 50), num("OUTPUT", -24, 12, 0, "dB"), num("ATTACK", 1, 7, 3),
        num("RELEASE", 1, 7, 4), list("RATIO", 4, 0, kFetRatio), list("SIDECHN", 3, 0, kScInputs) } },
    { "Overdrive", "OD", kFamilyDrive, 4,
      { pct("DRIVE", 50), pct("TONE", 80), num("LEVEL", -12, 12, 0, "dB"), pct("MIX", 127) } },
    { "Digiclip", "DIG", kFamilyDrive, 4,
      { pct("DRIVE", 50), pct("FOLD", 0), num("LEVEL", -12, 12, 0, "dB"), pct("MIX", 127) } },
    { "Bit Crush", "CRSH", kFamilyDrive, kCrushParamCount,
      { num("BITS", 1, 16, 8), num("RATE", 1, 64, 4), pct("MIX", 127), list("CH", 16, 0, kNoteChannels),
        pct("GLIDE", 0) } },
    { "Tape", "TAPE", kFamilyColour, 3,
      { pct("AMOUNT", 50), pct("TONE", 80), num("LEVEL", -12, 12, 0, "dB") } },
    { "Tube", "TUBE", kFamilyColour, 3,
      { pct("AMOUNT", 50), pct("BIAS", 40), num("LEVEL", -12, 12, 0, "dB") } },
    { "Brick", "BRCK", kFamilyColour, 3,
      { pct("AMOUNT", 50), pct("TONE", 64), num("LEVEL", -12, 12, 0, "dB") } },
    { "Console", "CONS", kFamilyColour, 3,
      { pct("AMOUNT", 50), pct("AIR", 40), num("LEVEL", -12, 12, 0, "dB") } },
    { "Flanger", "FLNG", kFamilyMotion, 5,
      { pct("RATE", 30), pct("DEPTH", 70), num("FEEDBK", -100, 100, 40), pct("DELAY", 40),
        pct("MIX", 64) } },
    { "Phaser", "PHAS", kFamilyMotion, 5,
      { pct("RATE", 30), pct("DEPTH", 80), num("FEEDBK", -100, 100, 40),
        list("STAGES", 2, 0, kPhaserStages), pct("MIX", 64) } },
    { "Chorus", "CHOR", kFamilyMotion, 7,
      { pct("RATE", 40), pct("DEPTH", 60), pct("DELAY", 64), num("VOICES", 2, 4, 3),
        pct("SPREAD", 90), pct("TONE", 100), pct("MIX", 64) } },
    { "Soft Clip", "SCLP", kFamilyDrive, 4,
      { pct("DRIVE", 40), pct("KNEE", 64), pct("TONE", 100), num("LEVEL", -12, 12, 0, "dB") } },
    { "Saturator", "SATU", kFamilyColour, 4,
      { pct("DRIVE", 45), pct("BIAS", 40), pct("TONE", 100), pct("MIX", 100) } },
    { "Diode", "DIOD", kFamilyDrive, 4,
      { pct("DRIVE", 40), pct("TONE", 90), num("LEVEL", -12, 12, 0, "dB"), pct("MIX", 127) } },
    { "Exciter", "EXCT", kFamilyColour, 3, { pct("FREQ", 70), pct("AMOUNT", 50), pct("MIX", 64) } },
    { "Reverb", "VERB", kFamilySpace, 6,
      { pct("SIZE", 90), pct("DAMP", 40), pct("PREDLY", 0), pct("DIFFUS", 80), pct("MIX", 40),
        list("HOLD", 1, 0, kOffOn) } },
    // Defaults are the old master Cassette's (0-100 there, 0-127 here).
    { "Cassette", "CASS", kFamilyColour, kCassetteParamCount,
      { pct("DRIVE", 38), pct("WOW", 38), pct("FLUTTER", 38), pct("HISS", 19), pct("DROPOUT", 25),
        pct("STEREO", 0), pct("LOW CUT", 25), pct("HI CUT", 51), pct("MIX", 127) } },
    // Punch-in only. Asplode's defaults are its patch's (the Config's 0-100 of 1.1.23b, as 0-127).
    { "Asplode", "ASPL", kFamilyMotion, kAsplodeParamCount,
      { pct("LEVEL", 127), pct("SPREAD", 23), pct("TIME", 51), pct("START", 127), pct("XFADE", 67),
        pct("PITCH", 127) } },
    { "Tape Stop", "STOP", kFamilyMotion, kTapeStopParamCount,
      { pct("TIME", 64), pct("CURVE", 64), pct("SPIN-UP", 0) } },
    { "Grey", "GREY", kFamilySpace, kFadeToGreyParamCount,
      { pct("AMOUNT", 96), list("TIME", 5, 2, kFadeToGreyTimes), pct("FEEDBK", 100), pct("NARROW", 100),
        pct("FADE", 80) } },
    { "Filter", "FILT", kFamilyEq, kFilterParamCount,
      { list("MODE", 2, 0, kFilterModes), list("SLOPE", 2, 1, kFilterSlopes),
        list("FLAVOUR", 2, 0, kFilterFlavours), pct("CUTOFF", 100), pct("RESO", 25), pct("DRIVE", 0),
        pct("MIX", 127), list("CH", 16, 0, kNoteChannels), pct("GLIDE", 0) } },
    { "Comb", "COMB", kFamilyEq, kCombParamCount,
      { list("TYPE", 1, 0, kCombTypes), pct("FREQ", 64), pct("FEEDBK", 100), pct("DAMP", 30),
        pct("MIX", 100), list("CH", 16, 0, kNoteChannels), pct("GLIDE", 0), num("POLY", 1, 8, 1),
        pct("FEEDBK+", 0) } },
    // Punch-in only, on trial. Asplode's defaults, with LENGTH for START (0: the shortest loop).
    { "Asplode2", "ASP2", kFamilyMotion, kAsplode2ParamCount,
      { pct("LEVEL", 127), pct("SPREAD", 23), pct("TIME", 51), pct("LENGTH", 0), pct("XFADE", 67),
        pct("PITCH", 127), pct("DRIFT", 0) } },
    // TwinBand's defaults (80-600 Hz and 1.5-9 kHz on the left, 100-700 Hz and 1.2-8 kHz on the right,
    // 0.13-0.21 Hz LFOs, the right a quarter turn ahead)
    { "TwinBand", "TWIN", kFamilyEq, kTwinBandParamCount,
      { hz("L HP MIN", 25), hz("L HP MAX", 63), hz("L LP MIN", 79), hz("L LP MAX", 112),
        hz("R HP MIN", 30), hz("R HP MAX", 65), hz("R LP MIN", 75), hz("R LP MAX", 110),
        lfoRate("L HP RATE", 20), lfoRate("L LP RATE", 30), lfoRate("R HP RATE", 26),
        lfoRate("R LP RATE", 28), list("SHAPE", 2, 0, kTwinShapes), pct("PHASE", 32),
        list("SLOPE", 1, 0, kTwinSlopes), pct("MIX", 127) } },
    { "SC Send", "SEND", kFamilyDynamics, kScSendParamCount,
      { list("BUS", 2, 0, kScBuses), pct("LEVEL", 127), num("DRY", -60, 0, 0, "dB") } },
    { "Vocoder", "VOCO", kFamilyMotion, kVocoderParamCount,
      { list("CARRIER", 2, 0, kScBuses), pct("ATTACK", 20), pct("RELEASE", 45),
        num("FORMANT", -12, 12, 0, "st"), pct("WIDTH", 50), pct("SIBILANT", 30),
        num("GAIN", 0, 24, 12, "dB"), pct("MIX", 127) } },
    { "NoiseRect", "NRCT", kFamilyDrive, kNoiseRectParamCount,
      { pct("AMOUNT", 127), pct("THRESH", 0), pct("TONE", 100), num("LEVEL", -12, 12, 0, "dB"),
        pct("MIX", 127) } },
    // FREQ 72: about 1 kHz
    { "Disperser", "DISP", kFamilyColour, kDisperserParamCount,
      { num("STAGES", 1, 96, 8), hz("FREQ", 72), pct("SPREAD", 0), pct("PINCH", 50),
        pct("MIX", 127) } },
    { "Choppr", "CHOP", kFamilyDynamics, kGateParamCount,
      { list("PATTERN", 12, 3, kGatePatternNames), list("RATE", 3, 1, kGateRates),
        num("LENGTH", 1, 16, 16), pctMax("WIDTH", 508, 96), pct("ATTACK", 10),
        pct("RELEASE", 20), pct("DEPTH", 127), pct("ACCENT", 127), pct("SWING", 0), num("R SHIFT", 0, 15, 0),
        num("STEP", 1, 16, 1), list("STEP LEN", 4, 3, kGateStepLens), num("BITS 1-8", -32768, 32767, 0),
        num("BITS 9-16", -32768, 32767, 0), list("CH", 16, 0, kNoteChannels),
        num("BITS LEN", -32768, 32767, 0) } },
    { "Shifter", "SHFT", kFamilyMotion, kShifterParamCount,
      { num("PITCH", -12, 12, 5, "st"), num("FINE", -50, 50, 0, "ct"), num("FORMANT", -12, 12, 0, "st"),
        list("LOCK", 1, 0, kOffOn), pct("SLOPPY", 0), pct("MIX", 127),
        list("TRACK", 1, 0, kShifterTracks), list("CH", 16, 0, kNoteChannels), pct("GLIDE", 0),
        num("POLY", 1, 3, 1) } },
    // RATE 68: about 50 frames a second, as LPC-10's 44
    { "Speek", "SPEK", kFamilyColour, kSpeechParamCount,
      { list("EXCITE", 3, 0, kSpeechExcites), num("TUNE", -24, 24, 0, "st"), pct("RATE", 68),
        num("BITS", 2, 8, 4), num("ORDER", 4, 16, 10), list("SR", 2, 0, kSpeechRates), pct("TONE", 100),
        num("LEVEL", -12, 12, 0, "dB"), pct("MIX", 127), num("CH", 1, 16, 1), pct("GLIDE", 0),
        num("POLY", 1, 8, 1) } },
    { "Smear", "SMR", kFamilyColour, kSmearParamCount,
      { pct("QUALITY", 80), pct("SMEAR", 40), pct("DIFFUSE", 0), hz("LOW", 0), hz("HIGH", 127), pct("MIX", 127),
        list("HOLD", 1, 0, kOffOn) } },
    // FREQ 31: about 110 Hz
    { "Wilter", "WILT", kFamilyEq, kWaveFilterParamCount,
      { list("TABLE", 5, 0, kWaveTables), pct("SCAN", 0), hz("FREQ", 31), num("HARMS", 4, 32, 16),
        pct("RESO", 64), num("STRETCH", -50, 50, 0), num("LEVEL", -12, 12, 0, "dB"), pct("MIX", 127),
        list("CH", 16, 0, kNoteChannels), pct("GLIDE", 0), num("POLY", 1, 8, 1), pct("FEEDBK", 0) } },
    // FREQ 54: about 300 Hz
    { "Ring Mod", "RING", kFamilyDrive, kRingParamCount,
      { list("SOURCE", 5, 0, kRingSourceNames), hz("FREQ", 54), pct("SPREAD", 0), num("LEVEL", -12, 12, 0, "dB"),
        pct("MIX", 127), list("CH", 16, 0, kNoteChannels), pct("GLIDE", 0) } },
    // ATTACK 10: about 0.2 ms; HOLD 25: about 100 ms; RELEASE 60: about 80 ms
    { "Gate", "GATE", kFamilyDynamics, kNoiseGateParamCount,
      { num("THRESH", -80, 0, -40, "dB"), num("RANGE", -80, 0, -80, "dB"), pct("ATTACK", 10), pct("HOLD", 25),
        pct("RELEASE", 60), list("SIDECHN", 3, 0, kScInputs) } },
    { "Loopr", "LOOP", kFamilyMotion, kLooprParamCount,
      { list("PLAY", 1, 0, kOffOn), list("LENGTH", 16, 14, kLooprLengths), num("PITCH", -24, 24, 0, "st"),
        num("FINE", -50, 50, 0, "ct"), pct("GLIDE", 0), list("MODE", 1, 0, kLooprModes), pct("MIX", 127),
        list("CH", 16, 0, kNoteChannels), list("RETRIG", 1, 0, kOffOn) } },
};

using polysynth::sdk::fastPow2;
using polysynth::sdk::fastSine;

inline float clampf(float x, float a, float b)
{
    return x < a ? a : x > b ? b : x;
}

// For coefficient updates only (std maths).
inline float dbToGain(float db)
{
    return std::pow(10.0f, db * 0.05f);
}
inline float lerpLog(float lo, float hi, float v)
{
    return lo * std::pow(hi / lo, v * (1.0f / 127.0f));
}
inline float coefFromMs(float ms)
{
    return ms <= 0.0f ? 0.0f : std::exp(-1.0f / (0.001f * ms * kFs));
}

// Per sample.
inline float fastDbToGain(float db)
{
    return fastPow2(db * 0.16609640f);
}
// log2 to about 0.005 (0.03 dB): enough for a level detector.
inline float fastLog2(float x)
{
    union
    {
        float f;
        uint32_t i;
    } u = { x };
    float y = static_cast<float>(static_cast<int>((u.i >> 23) & 255) - 128);
    u.i = (u.i & 0x007FFFFF) | 0x3F800000;
    return y + (-0.34484843f * u.f + 2.02466578f) * u.f - 0.65871759f;
}

// Bounded soft clip shaped like tanh near 0 (slope 1), never above 1.
inline float softTanh(float x)
{
    x = clampf(x, -4.0f, 4.0f);
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

inline float fastAsinh(float x)
{
    const float a = std::fabs(x);
    if (a < 0.02f)
    {
        return x * (1.0f - a * a * (1.0f / 6.0f));
    }
    const float y = 0.69314718f * fastLog2(a + std::sqrt(a * a + 1.0f));
    return x < 0.0f ? -y : y;
}

// Triangle fold: x up to +-1, then reflected back.
inline float fold(float x)
{
    float t = (clampf(x, -64.0f, 64.0f) + 1.0f) * 0.25f;
    t -= std::floor(t);
    return std::fabs(t * 4.0f - 2.0f) - 1.0f;
}

// Parabolic sine of one turn, for LFOs.
inline float parabolicSine(float ph)
{
    const float u = (ph - std::floor(ph)) * 2.0f - 1.0f;
    return 4.0f * u * (1.0f - std::fabs(u));
}

// RBJ cookbook biquads, normalised to a0 = 1.
void setPeak(Biquad& q, float f, float gainDb, float Q)
{
    const float A = dbToGain(gainDb * 0.5f);
    const float w = kTwoPi * clampf(f, 10.0f, kFs * 0.45f) / kFs;
    const float s = std::sin(w), c = std::cos(w);
    const float al = s / (2.0f * Q), a0 = 1.0f + al / A;
    q.b0 = (1.0f + al * A) / a0;
    q.b1 = -2.0f * c / a0;
    q.b2 = (1.0f - al * A) / a0;
    q.a1 = -2.0f * c / a0;
    q.a2 = (1.0f - al / A) / a0;
}

void setShelf(Biquad& q, float f, float gainDb, float S, bool high)
{
    const float A = dbToGain(gainDb * 0.5f);
    const float w = kTwoPi * clampf(f, 10.0f, kFs * 0.45f) / kFs;
    const float s = std::sin(w), c = std::cos(w);
    const float al = s * 0.5f * std::sqrt((A + 1.0f / A) * (1.0f / S - 1.0f) + 2.0f);
    const float sa = 2.0f * std::sqrt(A) * al;
    float a0;
    if (!high)
    {
        a0 = (A + 1.0f) + (A - 1.0f) * c + sa;
        q.b0 = A * ((A + 1.0f) - (A - 1.0f) * c + sa) / a0;
        q.b1 = 2.0f * A * ((A - 1.0f) - (A + 1.0f) * c) / a0;
        q.b2 = A * ((A + 1.0f) - (A - 1.0f) * c - sa) / a0;
        q.a1 = -2.0f * ((A - 1.0f) + (A + 1.0f) * c) / a0;
        q.a2 = ((A + 1.0f) + (A - 1.0f) * c - sa) / a0;
    }
    else
    {
        a0 = (A + 1.0f) - (A - 1.0f) * c + sa;
        q.b0 = A * ((A + 1.0f) + (A - 1.0f) * c + sa) / a0;
        q.b1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * c) / a0;
        q.b2 = A * ((A + 1.0f) + (A - 1.0f) * c - sa) / a0;
        q.a1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * c) / a0;
        q.a2 = ((A + 1.0f) - (A - 1.0f) * c - sa) / a0;
    }
}

void setPass(Biquad& q, float f, float Q, bool high)
{
    const float w = kTwoPi * clampf(f, 10.0f, kFs * 0.45f) / kFs;
    const float s = std::sin(w), c = std::cos(w), al = s / (2.0f * Q), a0 = 1.0f + al;
    if (high)
    {
        q.b0 = (1.0f + c) * 0.5f / a0;
        q.b1 = -(1.0f + c) / a0;
    }
    else
    {
        q.b0 = (1.0f - c) * 0.5f / a0;
        q.b1 = (1.0f - c) / a0;
    }
    q.b2 = q.b0;
    q.a1 = -2.0f * c / a0;
    q.a2 = (1.0f - al) / a0;
}

// Transposed direct form II.
inline float biquad(const Biquad& q, float z[2], float x)
{
    const float y = q.b0 * x + z[0];
    z[0] = q.b1 * x - q.a1 * y + z[1];
    z[1] = q.b2 * x - q.a2 * y;
    return y;
}

// WaveFilter: harmonic k's level in the table at SCAN (0..1), f its frequency in Hz.
float waveAmp(int table, float scan, int k, float f)
{
    const float kf = static_cast<float>(k);
    switch (table)
    {
        case 1: // PWM: the pulse narrows from a square
        {
            const float width = 0.5f - 0.45f * scan;
            return std::fabs(std::sin(3.1415927f * kf * width)) / kf;
        }
        case 2: // VOWEL: A, E, I, O, U's first two formants
        {
            static const float kF1[5] = { 800.0f, 400.0f, 270.0f, 450.0f, 325.0f };
            static const float kF2[5] = { 1200.0f, 2000.0f, 2300.0f, 800.0f, 700.0f };
            const float pos = scan * 3.999f;
            const int v = static_cast<int>(pos);
            const float t = pos - v;
            const float f1 = kF1[v] + t * (kF1[v + 1] - kF1[v]), f2 = kF2[v] + t * (kF2[v + 1] - kF2[v]);
            const float d1 = (f - f1) / (0.15f * f1), d2 = (f - f2) / (0.12f * f2);
            return 1.0f / (1.0f + d1 * d1) + 0.7f / (1.0f + d2 * d2) + 0.02f;
        }
        case 3: // SYNC: a peak riding up the harmonics, as a synced oscillator's
        {
            const float d = kf - (1.0f + 11.0f * scan);
            return (1.0f / (1.0f + 0.5f * d * d) + 0.1f) / std::sqrt(kf);
        }
        case 4: // ODDEVEN: from the odd harmonics to the even ones
            return ((k & 1) ? 1.0f - scan : scan) / kf + 0.01f;
        case 5: // COMB: notches walking through the harmonics
            return std::fabs(std::cos(1.5707963f * (kf - 1.0f) * scan)) / std::sqrt(kf) + 0.01f;
        default: // SAW: to a sine
            return std::pow(kf, -(1.0f + 3.0f * scan));
    }
}

// CE-CC 1.1.68: Comb and WaveFilter with CH set take FREQ from the note held on that MIDI channel
// (fx/noteBus), and keep the last one's pitch once it is let go. True when the pitch changed.
bool followNote(State& e, float channel)
{
    if (channel < 0.5f)
        return false;
    const float hz = notebus::heldHz(static_cast<int>(channel));
    if (hz <= 0.0f || hz == e.noteHz)
        return false;
    e.noteHz = hz;
    return true;
}

// CE-CC 1.1.74: GLIDE's time: 0 none, then 5 ms .. 2 s
inline float glideSeconds(float v)
{
    return v < 0.5f ? 0.0f : lerpLog(0.005f, 2.0f, v);
}

// One block's slide from hz toward target (about there after seconds: three time constants). A
// first note (hz 0) or no glide is there at once.
float glideTo(float hz, float target, float seconds, uint32_t n)
{
    if (hz <= 0.0f || seconds <= 0.0f)
        return target;
    const float octaves = std::log2(target / hz);
    if (std::fabs(octaves) < 1e-4f)
        return target;
    return hz * std::exp2(octaves * (1.0f - std::exp(-3.0f * n / (seconds * kFs))));
}

// CE-CC 1.1.75: Filter's and Ring Mod's frequency with CH set: the held note's (sliding over GLIDE),
// moved by the setting in semitones (64: on the note). 0 until the first note (the setting as Hz then).
float noteRelativeHz(State& e, float channel, float glide, float setting, uint32_t n, float zero = 64.0f)
{
    if (channel < 0.5f)
        return 0.0f;
    followNote(e, channel);
    if (e.noteHz <= 0.0f)
        return 0.0f;
    e.glideHz = glideTo(e.glideHz, e.noteHz, glideSeconds(glide), n);
    return e.glideHz * std::exp2((setting - zero) / 12.0f);
}

// The peaks: per harmonic { b0, a1, a2, level } at the start of the delay line (a band pass with 0 dB
// at its centre: b1 = 0, b2 = -b0); e.gain the makeup, so noise comes out about as loud as it went in.
// The peaks for one note: harmonics 1..count of f0 at peaks first.. (those above harms or the top
// silent), their levels from the table, the loudest at 1. Returns the makeup gain that brings noise
// through them out about as loud as it went in.
float wavePeaks(const float* p, float* c, int first, int count, float f0, int harms)
{
    const int table = static_cast<int>(p[kWaveTable]);
    const float scan = p[kWaveScan] / 127.0f;
    const float q = lerpLog(2.0f, 80.0f, p[kWaveReso]);
    const float stretch = 1.0f + 0.3f * p[kWaveStretch] / 50.0f;
    float loudest = 0.0f;
    for (int k = 1; k <= count; k++)
    {
        float* h = c + 4 * (first + k - 1);
        const float f = f0 * std::pow(static_cast<float>(k), stretch);
        if (k > harms || f > kFs * 0.45f)
        {
            h[3] = 0.0f;
            continue;
        }
        const float w = kTwoPi * f / kFs, al = std::sin(w) / (2.0f * q), a0 = 1.0f + al;
        h[0] = al / a0;
        h[1] = -2.0f * std::cos(w) / a0;
        h[2] = (1.0f - al) / a0;
        h[3] = waveAmp(table, scan, k, f);
        loudest = std::fmax(loudest, h[3]);
    }
    float power = 0.0f; // of white noise through the peaks, as a share of what went in
    for (int k = 1; k <= count; k++)
    {
        float* h = c + 4 * (first + k - 1);
        h[3] = loudest > 0.0f ? h[3] / loudest : 0.0f;
        const float f = f0 * std::pow(static_cast<float>(k), stretch);
        power += h[3] * h[3] * 3.1415927f * f / (q * kFs);
    }
    // the peaks overlap at low Q and add up louder than their powers say: measured on noise
    const float overlap = std::fmin(1.75f, 0.48f * std::pow(q / 2.0f, 0.49f));
    const float makeup = power > 0.0f ? overlap / std::sqrt(power) : 1.0f;
    return makeup > 60.0f ? 60.0f : makeup;
}

void prepareWaveFilter(State& e)
{
    const float* p = e.param;
    const float f0 = (p[kWaveChannel] > 0.5f && e.glideHz > 0.0f) ? e.glideHz : hzOf(p[kWaveFreq]);
    e.gain = wavePeaks(p, e.delay, 0, kWaveMaxHarms, f0, static_cast<int>(p[kWaveHarms])) * dbToGain(p[kWaveLevel]);
}

void prepare(State& e, const Slot& slot)
{
    const Desc& d = describe(slot.type);
    if (slot.type != e.type)
    {
        reset(e);
        e.type = slot.type;
    }
    for (int i = 0; i < kParams; i++)
    {
        const int16_t v =
          i < d.count ? std::clamp<int16_t>(slot.params[i], d.p[i].min, d.p[i].max) : 0;
        e.p[i] = slot.params[i];
        e.param[i] = static_cast<float>(v);
    }
    const float* p = e.param;
    switch (slot.type)
    {
        case kEq3:
            setShelf(e.q[0], lerpLog(30.0f, 500.0f, p[0]), p[1], 0.8f, false);
            setPeak(e.q[1], lerpLog(150.0f, 9000.0f, p[2]), p[3],
                    0.3f * std::pow(26.0f, p[4] / 127.0f));
            setShelf(e.q[2], lerpLog(1500.0f, 16000.0f, p[5]), p[6], 0.8f, true);
            break;
        case kPq:
            setShelf(e.q[0], lerpLog(30.0f, 450.0f, p[0]), p[1], 0.4f + 1.1f * p[2] / 127.0f, false);
            setPeak(e.q[1], lerpLog(100.0f, 3000.0f, p[3]), p[4],
                    0.4f * std::pow(25.0f, p[5] / 127.0f));
            setPeak(e.q[2], lerpLog(400.0f, 10000.0f, p[6]), p[7],
                    0.4f * std::pow(25.0f, p[8] / 127.0f));
            setShelf(e.q[3], lerpLog(2000.0f, 18000.0f, p[9]), p[10], 0.4f + 1.1f * p[11] / 127.0f,
                     true);
            setPass(e.q[4], lerpLog(20.0f, 400.0f, p[12]), 0.707f, true);
            setPass(e.q[5], lerpLog(3000.0f, 20000.0f, p[13]), 0.707f, false);
            break;
        case kOverdrive:
        case kDiode: setPass(e.q[0], lerpLog(900.0f, 14000.0f, p[1]), 0.707f, false); break;
        case kSoftClip:
        case kSaturate: setPass(e.q[0], lerpLog(900.0f, 14000.0f, p[2]), 0.707f, false); break;
        case kExciter: setPass(e.q[0], lerpLog(1500.0f, 12000.0f, p[0]), 0.707f, true); break;
        case kTape:
            setPass(e.q[0], lerpLog(3500.0f, 18000.0f, p[1]), 0.6f, false);
            setShelf(e.q[1], 90.0f, 2.5f * p[0] / 127.0f, 0.7f, false); // head bump
            break;
        case kTransformer: setPass(e.q[0], lerpLog(2500.0f, 16000.0f, p[1]), 0.5f, false); break;
        case kConsole: setShelf(e.q[0], 9000.0f, 5.0f * p[1] / 127.0f, 0.7f, true); break;
        case kCassette:
        {
            const float k = 1.0f / 127.0f;
            const cassette::Params cp{ p[kCassetteDrive] * k,   p[kCassetteWow] * k,
                                       p[kCassetteFlutter] * k, p[kCassetteLowCut] * k,
                                       p[kCassetteHighCut] * k, p[kCassetteHiss] * k,
                                       p[kCassetteDropout] * k, p[kCassetteMix] * k,
                                       p[kCassetteStereo] * k };
            cassette::setParams(e.tape, cp);
            break;
        }
        case kVocoder: e.count = 0; break; // runVocoder sets its bands up again
        case kTwinBand:
            if (e.twinSeed[0] == 0) // since reset(): each LFO its own random sequence
            {
                for (int i = 0; i < 4; i++)
                {
                    e.twinSeed[i] = 0x1234u + static_cast<uint32_t>(i) * 7919u;
                    lfo::restart(e.twin[i], e.twinSeed[i]);
                }
            }
            break;
        case kChorus: // TONE: the wet one-pole low pass
            e.gain = 1.0f - std::exp(-kTwoPi * lerpLog(1500.0f, 18000.0f, p[5]) / kFs);
            break;
        case kWaveFilter:
            if (e.delay)
                prepareWaveFilter(e);
            break;
        case kDisperser: // the stages' all-pass coefficients, at the start of the delay line
            if (e.delay)
            {
                const int stages = static_cast<int>(p[kDisperserStages]);
                const float centre = hzOf(p[kDisperserFreq]);
                const float octaves = 6.0f * p[kDisperserSpread] / 127.0f;
                const float q = lerpLog(0.5f, 8.0f, p[kDisperserPinch]);
                for (int i = 0; i < stages; i++)
                {
                    const float t = stages > 1 ? static_cast<float>(i) / (stages - 1) - 0.5f : 0.0f;
                    const float f = clampf(centre * std::exp2(octaves * t), 20.0f, kFs * 0.45f);
                    const float w = kTwoPi * f / kFs, al = std::sin(w) / (2.0f * q);
                    e.delay[2 * i] = -2.0f * std::cos(w) / (1.0f + al);  // a1
                    e.delay[2 * i + 1] = (1.0f - al) / (1.0f + al);      // a2
                }
            }
            break;
        default: break;
    }
    e.ready = true;
}

void runEq(State& e, int bands, float* l, float* r, uint32_t n, float out)
{
    uint32_t used = (1u << bands) - 1u;
    if (bands == 6) // PQ: a cut at the end of its range is off
    {
        if (e.param[12] <= 0.0f)
            used &= ~(1u << 4);
        if (e.param[13] >= 127.0f)
            used &= ~(1u << 5);
    }
    for (int c = 0; c < (r ? 2 : 1); c++)
    {
        float* x = c ? r : l;
        for (uint32_t i = 0; i < n; i++)
        {
            float v = x[i];
            for (int b = 0; b < bands; b++)
            {
                if ((used >> b) & 1u)
                    v = biquad(e.q[b], e.z[c][b], v);
            }
            x[i] = v * out;
        }
    }
}

// Gain reduction in dB (>= 0) for a level in dB: threshold, ratio, soft knee.
inline float gainReduction(float levelDb, float thr, float ratio, float knee)
{
    const float over = levelDb - thr, slope = 1.0f - 1.0f / ratio;
    if (knee > 0.01f && over > -knee * 0.5f && over < knee * 0.5f)
    {
        const float t = over + knee * 0.5f;
        return slope * t * t / (2.0f * knee);
    }
    return over > 0.0f ? over * slope : 0.0f;
}

void runDynamics(State& e, Type type, float* l, float* r, uint32_t n)
{
    const float* p = e.param;
    float thr, ratio, knee = 0.0f, att, rel, makeup, mix = 1.0f, scHp = 0.0f;
    bool limit = false, fet = false, autoRelease = false;
    switch (type)
    {
        case kComp:
            thr = p[0];
            ratio = 1.0f + 19.0f * std::pow(p[1] / 127.0f, 1.5f);
            knee = p[4];
            att = lerpLog(0.1f, 100.0f, p[2]);
            rel = lerpLog(10.0f, 2000.0f, p[3]);
            makeup = p[5];
            mix = p[6] / 127.0f;
            break;
        case kLimit:
            thr = p[0];
            ratio = 1000.0f;
            att = 0.02f;
            rel = lerpLog(5.0f, 500.0f, p[1]);
            makeup = p[2];
            limit = true;
            break;
        case kGlue:
        {
            static const float R[3] = { 2.0f, 4.0f, 10.0f };
            static const float A[6] = { 0.1f, 0.3f, 1.0f, 3.0f, 10.0f, 30.0f };
            static const float RL[5] = { 100.0f, 200.0f, 400.0f, 800.0f, 1200.0f };
            thr = p[0];
            ratio = R[static_cast<int>(p[1]) % 3];
            knee = 6.0f;
            att = A[static_cast<int>(p[2]) % 6];
            autoRelease = static_cast<int>(p[3]) >= 5;
            rel = autoRelease ? 300.0f : RL[static_cast<int>(p[3]) % 5];
            makeup = p[4];
            mix = p[5] / 127.0f;
            scHp = 60.0f;
            break;
        }
        default: // FET: the input drives the signal into a fixed threshold
        {
            static const float R[5] = { 4.0f, 8.0f, 12.0f, 20.0f, 100.0f };
            static const float A[7] = { 0.8f, 0.4f, 0.2f, 0.1f, 0.05f, 0.03f, 0.02f };
            static const float RL[7] = { 1100.0f, 600.0f, 300.0f, 150.0f, 100.0f, 70.0f, 50.0f };
            thr = -20.0f;
            ratio = R[static_cast<int>(p[4]) % 5];
            att = A[static_cast<int>(p[2]) - 1];
            rel = RL[static_cast<int>(p[3]) - 1];
            knee = 2.0f;
            makeup = p[1];
            fet = true;
            break;
        }
    }

    const float inputDb = fet ? p[0] * (30.0f / 127.0f) : limit ? p[2] : 0.0f;
    const float gIn = dbToGain(inputDb), gOut = dbToGain(fet || !limit ? makeup : 0.0f);
    const float ca = coefFromMs(att), cr = coefFromMs(rel);
    const float slowCoef = coefFromMs(2000.0f), fastRel = coefFromMs(120.0f),
                slowRel = coefFromMs(900.0f);
    const float hpA = scHp > 0.0f ? std::exp(-kTwoPi * scHp / kFs) : 0.0f;
    // CE-CC: SIDECHAIN: the detector listens to a bus (nothing sent there: nothing to react to)
    const int scParam = type == kComp ? kCompSidechain : type == kLimit ? kLimitSidechain
                        : type == kGlue ? kGlueSidechain : kFetSidechain;
    const int scBus = static_cast<int>(p[scParam]) - 1;
    const float* scL = nullptr;
    const float* scR = nullptr;
    static const float kSilence[sidechain::kBlock] = {};
    if (scBus >= 0)
    {
        scL = sidechain::left(scBus);
        scR = sidechain::right(scBus);
        if (scL == nullptr || n > static_cast<uint32_t>(sidechain::kBlock))
            scL = scR = kSilence;
    }
    const float ceiling = limit ? dbToGain(thr) : 1.0f;
    float grPeak = 0.0f;

    for (uint32_t i = 0; i < n; i++)
    {
        const float xl = l[i] * gIn, xr = r ? r[i] * gIn : xl;
        float dl = scL ? scL[i] * gIn : xl, dr = scL ? scR[i] * gIn : xr, g, grDb;
        if (hpA > 0.0f) // sidechain high pass
        {
            e.hp[0] = hpA * e.hp[0] + (1.0f - hpA) * dl;
            dl -= e.hp[0];
            e.hp[1] = hpA * e.hp[1] + (1.0f - hpA) * dr;
            dr -= e.hp[1];
        }
        const float level = std::max(std::fabs(dl), std::fabs(dr));
        if (limit) // instant attack, then a release
        {
            const float want = level > ceiling ? level : 0.0f;
            e.env = want > e.env ? want : cr * e.env + (1.0f - cr) * want;
            g = e.env > ceiling ? ceiling / e.env : 1.0f;
            grDb = -6.0206f * fastLog2(g);
        }
        else
        {
            float c = level > e.env ? ca : cr;
            if (autoRelease && level <= e.env) // a fast release for peaks, a slow one for the body
            {
                e.env2 = e.env2 * slowCoef + (1.0f - slowCoef) * level;
                c = e.env > 2.0f * e.env2 ? fastRel : slowRel;
            }
            e.env = c * e.env + (1.0f - c) * level;
            grDb = gainReduction(6.0206f * fastLog2(e.env + 1e-9f), thr, ratio, knee);
            g = fastDbToGain(-grDb);
        }
        grPeak = std::max(grPeak, grDb);

        float yl = xl * g * gOut, yr = xr * g * gOut;
        if (fet)
        {
            yl = softTanh(yl * 1.1f) * (1.0f / 1.1f);
            yr = softTanh(yr * 1.1f) * (1.0f / 1.1f);
        }
        if (limit)
        {
            yl = clampf(yl, -ceiling, ceiling);
            yr = clampf(yr, -ceiling, ceiling);
        }
        if (mix < 0.999f)
        {
            yl = mix * yl + (1.0f - mix) * l[i];
            yr = mix * yr + (1.0f - mix) * (r ? r[i] : l[i]);
        }
        l[i] = yl;
        if (r)
            r[i] = yr;
    }
    e.gainReductionDb = e.gainReductionDb * 0.8f + grPeak * 0.2f;
}

// Every drive and colour is unity gain for a small signal.
void runDrive(State& e, Type type, float* l, float* r, uint32_t n)
{
    const float* p = e.param;
    // CE-CC 1.1.78: Bit Crush following a note: its sample rate, RATE semitones above it (1: on it)
    const float noteHz =
      type == kCrush ? noteRelativeHz(e, p[kCrushChannel], p[kCrushGlide], p[kCrushRate], n, 1.0f) : 0.0f;
    const float crushPhase = e.env; // both sides start the block at the same phase
    for (int c = 0; c < (r ? 2 : 1); c++)
    {
        float* x = c ? r : l;
        float* z = e.z[c][0];
        switch (type)
        {
            case kOverdrive:
            {
                const float g = 1.0f + 39.0f * p[0] / 127.0f, lvl = dbToGain(p[2]), mix = p[3] / 127.0f;
                for (uint32_t i = 0; i < n; i++)
                {
                    const float in = x[i];
                    const float y = biquad(e.q[0], z, softTanh(in * g) / g) * lvl;
                    x[i] = mix * y + (1.0f - mix) * in;
                }
                break;
            }
            case kDigital: // a hard clip, folded back more and more
            {
                const float g = 1.0f + 39.0f * p[0] / 127.0f, fo = p[1] / 127.0f, lvl = dbToGain(p[2]),
                            mix = p[3] / 127.0f;
                for (uint32_t i = 0; i < n; i++)
                {
                    const float in = x[i], s = in * g;
                    const float y = (clampf(s, -1.0f, 1.0f) * (1.0f - fo) + fold(s) * fo) / g * lvl;
                    x[i] = mix * y + (1.0f - mix) * in;
                }
                break;
            }
            case kCrush:
            {
                const uint32_t hold = static_cast<uint32_t>(p[kCrushRate]);
                const float mix = p[kCrushMix] / 127.0f, steps = std::pow(2.0f, p[kCrushBits] - 1.0f);
                if (noteHz > 0.0f) // CE-CC 1.1.78: following a note: a new sample at its rate (e.env the phase)
                {
                    const float step = std::fmin(1.0f, noteHz / kFs);
                    float phase = crushPhase;
                    for (uint32_t i = 0; i < n; i++)
                    {
                        const float in = x[i];
                        phase += step;
                        if (phase >= 1.0f)
                        {
                            phase -= 1.0f;
                            e.hold[c] = std::floor(clampf(in, -1.0f, 1.0f) * steps + 0.5f) / steps;
                        }
                        x[i] = mix * e.hold[c] + (1.0f - mix) * in;
                    }
                    e.env = phase;
                    break;
                }
                for (uint32_t i = 0; i < n; i++)
                {
                    const float in = x[i];
                    if (((e.count + i) % hold) == 0u)
                        e.hold[c] = std::floor(clampf(in, -1.0f, 1.0f) * steps + 0.5f) / steps;
                    x[i] = mix * e.hold[c] + (1.0f - mix) * in;
                }
                break;
            }
            case kTape: // soft saturation, a rolled-off top, a head bump
            {
                const float a = 0.3f + 4.0f * p[0] / 127.0f, lvl = dbToGain(p[2]);
                for (uint32_t i = 0; i < n; i++)
                {
                    float y = softTanh(x[i] * a) / a;
                    y = biquad(e.q[0], e.z[c][0], y);
                    y = biquad(e.q[1], e.z[c][1], y);
                    x[i] = y * lvl;
                }
                break;
            }
            case kTube: // asymmetric: even harmonics, the bias taken out
            {
                const float a = 0.3f + 5.0f * p[0] / 127.0f, tb = softTanh(0.35f * p[1] / 127.0f),
                            bias = 0.35f * p[1] / 127.0f, lvl = dbToGain(p[2]);
                const float norm = 1.0f / (a * (1.0f - tb * tb));
                for (uint32_t i = 0; i < n; i++)
                {
                    const float y = (softTanh(x[i] * a + bias) - tb) * norm;
                    e.dc[c] += 0.0005f * (y - e.dc[c]);
                    x[i] = (y - e.dc[c]) * lvl;
                }
                break;
            }
            case kTransformer: // the lows saturate first, the top rolls off
            {
                const float a = 0.3f + 4.0f * p[0] / 127.0f, lvl = dbToGain(p[2]);
                for (uint32_t i = 0; i < n; i++)
                {
                    const float v = x[i];
                    e.lp[c] += 0.02f * (v - e.lp[c]);
                    float y = softTanh(e.lp[c] * a * 1.8f) / (a * 1.8f) + (v - e.lp[c]);
                    x[i] = biquad(e.q[0], z, y) * lvl;
                }
                break;
            }
            case kSoftClip: // linear, then a tanh shoulder: KNEE sets where
            {
                const float g = 1.0f + 23.0f * p[0] / 127.0f, th = 0.95f - 0.9f * p[1] / 127.0f,
                            lvl = dbToGain(p[3]);
                for (uint32_t i = 0; i < n; i++)
                {
                    const float v = x[i], a = std::fabs(v) * g;
                    float y = a <= th ? a : th + (1.0f - th) * softTanh((a - th) / (1.0f - th));
                    y = (v < 0.0f ? -y : y) / g;
                    x[i] = biquad(e.q[0], z, y) * lvl;
                }
                break;
            }
            case kSaturate: // asymmetric: even harmonics, the offset taken out
            {
                const float a = 0.3f + 5.0f * p[0] / 127.0f, bias = 0.4f * p[1] / 127.0f,
                            mix = p[3] / 127.0f, tb = softTanh(bias);
                const float norm = 1.0f / (a * (1.0f - tb * tb));
                for (uint32_t i = 0; i < n; i++)
                {
                    const float in = x[i];
                    const float y = (softTanh(in * a + bias) - tb) * norm;
                    e.dc[c] += 0.0005f * (y - e.dc[c]);
                    x[i] = mix * biquad(e.q[0], z, y - e.dc[c]) + (1.0f - mix) * in;
                }
                break;
            }
            case kDiode: // a diode pair: logarithmic, never flat
            {
                const float g = 1.0f + 19.0f * p[0] / 127.0f, lvl = dbToGain(p[2]), mix = p[3] / 127.0f;
                for (uint32_t i = 0; i < n; i++)
                {
                    const float in = x[i];
                    const float y = biquad(e.q[0], z, fastAsinh(in * g) / g) * lvl;
                    x[i] = mix * y + (1.0f - mix) * in;
                }
                break;
            }
            case kExciter: // only the harmonics the top makes are added
            {
                const float g = 1.0f + 11.0f * p[1] / 127.0f, mix = p[2] / 127.0f;
                for (uint32_t i = 0; i < n; i++)
                {
                    const float in = x[i], hp = biquad(e.q[0], z, in), s = hp * g;
                    const float y = softTanh(s + 0.25f * s * std::fabs(s)) / g - hp;
                    e.dc[c] += 0.0005f * (y - e.dc[c]);
                    x[i] = in + mix * (y - e.dc[c]);
                }
                break;
            }
            default: // console: a gentle asymmetric clip and some air
            {
                const float a = 0.2f + 2.5f * p[0] / 127.0f, lvl = dbToGain(p[2]);
                const float tb = softTanh(0.05f * a), norm = 1.0f / (a * (1.0f - tb * tb));
                for (uint32_t i = 0; i < n; i++)
                {
                    const float y = (softTanh(x[i] * a + 0.05f * a) - tb) * norm;
                    x[i] = biquad(e.q[0], z, y) * lvl;
                }
                break;
            }
        }
    }
    e.count += n;
}

void runFlangerPhaser(State& e, Type type, float* l, float* r, uint32_t n)
{
    const float* p = e.param;
    const float rate = 0.05f * std::pow(200.0f, p[0] / 127.0f), depth = p[1] / 127.0f;
    const float fb = clampf(p[2] / 100.0f, -0.95f, 0.95f), mix = p[4] / 127.0f, inc = rate / kFs;
    const float flangerBase = 0.0004f * kFs * (0.3f + 1.7f * p[3] / 127.0f);
    static const uint8_t kStages[3] = { 4, 6, 8 };
    const uint32_t stages = kStages[static_cast<int>(p[3]) % 3];

    for (uint32_t i = 0; i < n; i++)
    {
        const float lfo = 0.5f - 0.5f * fastSine(e.lfo + 0.25f);
        e.lfo += inc;
        if (e.lfo >= 1.0f)
            e.lfo -= 1.0f;

        if (type == kFlanger)
        {
            if (!e.delay)
                return;
            const float d = clampf(flangerBase * (1.0f - 0.9f * depth * lfo), 1.0f,
                                   static_cast<float>(kFlangerLength) - 2.0f);
            const uint32_t w = e.writeIdx & (kFlangerLength - 1);
            float rp = static_cast<float>(w) - d;
            if (rp < 0.0f)
                rp += static_cast<float>(kFlangerLength);
            const uint32_t i0 = static_cast<uint32_t>(rp), i1 = (i0 + 1u) & (kFlangerLength - 1);
            const float fr = rp - static_cast<float>(i0);
            for (int c = 0; c < (r ? 2 : 1); c++)
            {
                float* x = c ? r : l;
                float* line = e.delay + c * kFlangerLength;
                const float in = x[i], v = line[i0] * (1.0f - fr) + line[i1] * fr;
                line[w] = clampf(in + fb * v, -2.0f, 2.0f);
                x[i] = in + (v - in) * 0.5f * mix;
            }
        }
        else
        {
            const float f = 200.0f * fastPow2(4.3219281f * depth * lfo); // 200 Hz * 20^(depth lfo)
            const float w = 3.14159265f * f / kFs, a = (1.0f - w) / (1.0f + w);
            for (int c = 0; c < (r ? 2 : 1); c++)
            {
                float* x = c ? r : l;
                const float in = x[i];
                float v = in + fb * e.fb[c];
                for (uint32_t k = 0; k < stages; k++)
                {
                    const float y = -a * v + e.ap[c][k];
                    e.ap[c][k] = v + a * y;
                    v = y;
                }
                e.fb[c] = clampf(v, -2.0f, 2.0f);
                x[i] = in + (v - in) * 0.5f * mix;
            }
        }
        e.writeIdx++;
    }
}

// Per channel the line is written once and read at VOICES taps whose delay swings round DELAY,
// evenly spread in LFO phase. The right channel's taps are SPREAD * half a cycle behind.
void runChorus(State& e, float* l, float* r, uint32_t n)
{
    if (!e.delay)
        return;
    const float* p = e.param;
    const uint32_t voices = static_cast<uint32_t>(clampf(p[3], 2.0f, 4.0f));
    const float inc = 0.1f * std::pow(50.0f, p[0] / 127.0f) / kFs;
    const float base = 0.001f * kFs * (4.0f + 10.0f * p[2] / 127.0f);
    const float swing = 0.5f * base * p[1] / 127.0f, mix = p[6] / 127.0f, off = 0.5f * p[4] / 127.0f;
    const float tone = e.gain, inv = 1.0f / static_cast<float>(voices);
    const float maxd = static_cast<float>(kDelayLength) - 2.0f;

    for (uint32_t i = 0; i < n; i++)
    {
        const uint32_t w = e.writeIdx & (kDelayLength - 1);
        for (int c = 0; c < (r ? 2 : 1); c++)
        {
            float* x = c ? r : l;
            float* line = e.delay + c * kDelayLength;
            const float in = x[i];
            float wet = 0.0f;
            line[w] = in;
            for (uint32_t k = 0; k < voices; k++)
            {
                const float ph = e.lfo + static_cast<float>(k) * inv + (c ? off : 0.0f);
                const float d = clampf(base + swing * parabolicSine(ph), 1.0f, maxd);
                float rp = static_cast<float>(w) - d;
                if (rp < 0.0f)
                    rp += static_cast<float>(kDelayLength);
                const uint32_t i0 = static_cast<uint32_t>(rp), i1 = (i0 + 1u) & (kDelayLength - 1);
                const float fr = rp - static_cast<float>(i0);
                wet += line[i0] * (1.0f - fr) + line[i1] * fr;
            }
            e.lp[c] += tone * (wet * inv - e.lp[c]);
            x[i] = in + (e.lp[c] - in) * mix;
        }
        e.lfo += inc;
        if (e.lfo >= 1.0f)
            e.lfo -= 1.0f;
        e.writeIdx++;
    }
}

// Multimode filter. States per channel in e.ap[c]: Clean/Dirty use two state-variable filters
// (zero-delay feedback, Cytomic's form; 0-1 the first, 2-3 the second for 24 dB) or one-pole TPT
// stages (6 dB); Ladder is a zero-delay four-pole ladder (0-3) with a soft clip where the resonance
// comes back in, its slopes and the HP/BP modes mixed from its taps (Oberheim style).
void runFilter(State& e, float* l, float* r, uint32_t n)
{
    const float* p = e.param;
    const int mode = static_cast<int>(p[kFilterMode]);
    const int slope = static_cast<int>(p[kFilterSlope]);
    const int flavour = static_cast<int>(p[kFilterFlavour]);
    const float noteHz = noteRelativeHz(e, p[kFilterChannel], p[kFilterGlide], p[kFilterCutoff], n);
    const float hz = clampf(noteHz > 0.0f ? noteHz : 20.0f * std::pow(1000.0f, p[kFilterCutoff] / 127.0f), 20.0f,
                            0.45f * kFs);
    const float res = p[kFilterReso] / 127.0f;
    const float drive = 1.0f + 7.0f * p[kFilterDrive] / 127.0f;
    const float mix = p[kFilterMix] / 127.0f;
    const bool driven = drive > 1.001f || flavour == 2;

    const float g = std::tan(3.14159265f * hz / kFs);
    const float G = g / (1.0f + g), beta = 1.0f / (1.0f + g);
    // state-variable filters: k = 1/Q; the 24 dB pair puts the resonance on the second one
    const float kRes = 2.0f - 1.96f * res;
    const float kFirst = slope == 2 ? 1.414f : kRes;
    auto svfCoefs = [g](float k, float& a1, float& a2, float& a3) {
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    };
    float a1, a2, a3, b1, b2, b3;
    svfCoefs(kFirst, a1, a2, a3);
    svfCoefs(kRes, b1, b2, b3);
    // ladder: feedback up to just short of self-oscillation, with the bass it costs made up
    const float kLadder = 3.9f * res;
    const float G2 = G * G, G4 = G2 * G2;
    const float ladderMakeup = 1.0f + 0.5f * kLadder;

    for (int c = 0; c < (r ? 2 : 1); c++)
    {
        float* x = c ? r : l;
        float* s = e.ap[c];
        for (uint32_t i = 0; i < n; i++)
        {
            const float in = x[i];
            float v = in * drive;
            if (driven)
                v = softTanh(v);
            float y;
            if (flavour == 1) // ladder
            {
                const float S = G2 * G * beta * s[0] + G2 * beta * s[1] + G * beta * s[2] + beta * s[3];
                float u = (v * ladderMakeup - kLadder * S) / (1.0f + kLadder * G4);
                u = softTanh(u);
                float t = u, tap[4];
                for (int k = 0; k < 4; k++)
                {
                    const float w = (t - s[k]) * G;
                    t = w + s[k];
                    s[k] = t + w;
                    tap[k] = t;
                }
                if (mode == 0)
                    y = slope == 0 ? tap[0] : slope == 1 ? tap[1] : tap[3];
                else if (mode == 1)
                    y = slope == 0   ? u - tap[0]
                        : slope == 1 ? u - 2.0f * tap[0] + tap[1]
                                     : u - 4.0f * tap[0] + 6.0f * tap[1] - 4.0f * tap[2] + tap[3];
                else
                    y = slope == 2 ? 4.0f * (tap[1] - 2.0f * tap[2] + tap[3]) : 2.0f * (tap[0] - tap[1]);
            }
            else if (slope == 0) // 6 dB: one-pole stages (BP: a high pass into a low pass)
            {
                const float w = (v - s[0]) * G;
                const float lp = w + s[0];
                s[0] = lp + w;
                if (mode == 0)
                    y = lp;
                else if (mode == 1)
                    y = v - lp;
                else
                {
                    const float hp = v - lp;
                    const float w2 = (hp - s[1]) * G;
                    y = w2 + s[1];
                    s[1] = y + w2;
                }
                if (flavour == 2)
                    y = softTanh(y);
            }
            else // 12 or 24 dB: one or two state-variable filters
            {
                float t = v;
                const int stages = slope == 2 ? 2 : 1;
                for (int k = 0; k < stages; k++)
                {
                    float* st = s + 2 * k;
                    const bool last = k == stages - 1;
                    const float c1 = last ? b1 : a1, c2 = last ? b2 : a2, c3 = last ? b3 : a3;
                    const float kk = last ? kRes : kFirst;
                    const float v3 = t - st[1];
                    float v1 = c1 * st[0] + c2 * v3;
                    const float v2 = st[1] + c2 * st[0] + c3 * v3;
                    if (flavour == 2)
                        v1 = softTanh(v1); // dirty: the resonance saturates
                    st[0] = 2.0f * v1 - st[0];
                    st[1] = 2.0f * v2 - st[1];
                    t = mode == 0 ? v2 : mode == 1 ? t - kk * v1 - v2 : kk * v1;
                }
                y = t;
            }
            x[i] = in + (y - in) * mix;
        }
    }
}

// CE-CC 1.1.92: FEEDBK+ raises FEEDBK's top from 0.97 toward 0.9995, the repeats ringing on toward a
// note of their own (the soft clip in the loop holds them): what is left of 1 shrinks evenly in steps of
// the knob, so the ring time grows evenly (about 0.3 s to 20 s). At 0 it is as before.
inline float combFeedback(const float* p)
{
    const float plus = p[kCombFeedbackPlus] / 127.0f;
    const float top = plus <= 0.0f ? 0.97f : 1.0f - 0.03f * std::exp2(-5.9f * plus); // 2^-5.9: 1/60
    return top * p[kCombFeedback] / 127.0f;
}

// the wet level: down as the peaks grow, but no further than at 0.97, so the ringing stays audible
inline float combLevel(float fb)
{
    return std::sqrt(1.0f - std::fmin(fb, 0.97f));
}

// CE-CC 1.1.76: a polyphonic Comb (CH set, POLY above 1, a bank from the pool): a comb per voice,
// voice 1 on the slot's delay line, the others in the bank. The held notes (the newest POLY) keep
// their voices; a new note takes the free voice nearest to it and slides there over GLIDE. A let-go
// voice stops taking the input and rings out; with no note held the last ones stay on.
void runCombPoly(State& e, float* l, float* r, uint32_t n, int poly)
{
    const float* p = e.param;
    CombBank& b = *e.comb;
    if (!b.ready)
    {
        std::memset(&b, 0, sizeof(b));
        b.ready = true;
    }
    float hz[kCombVoices];
    const int count = notebus::heldNotes(static_cast<int>(p[kCombChannel]), hz, poly);
    if (count > 0)
    {
        float want[kCombVoices];
        bool placed[kCombVoices] = {};
        for (int j = 0; j < count; j++)
            want[j] = std::log2(clampf(hz[j], 45.0f, 5000.0f));
        for (int v = 0; v < kCombVoices; v++)
        {
            if (!b.on[v])
                continue;
            b.on[v] = 0;
            for (int j = 0; j < count && v < poly; j++)
            {
                if (!placed[j] && std::fabs(want[j] - b.target[v]) < 1e-4f)
                {
                    placed[j] = true;
                    b.on[v] = 1;
                    break;
                }
            }
        }
        for (int j = 0; j < count; j++)
        {
            if (placed[j])
                continue;
            int best = -1;
            float bestDist = 1e9f;
            for (int v = 0; v < poly; v++)
            {
                if (b.on[v])
                    continue;
                const float d = b.pitch[v] > 0.0f ? std::fabs(b.pitch[v] - want[j]) : 1e6f;
                if (d < bestDist)
                {
                    bestDist = d;
                    best = v;
                }
            }
            if (best < 0)
                break;
            b.on[best] = 1;
            b.asleep[best] = 0;
            b.target[best] = want[j];
            if (p[kCombGlide] < 0.5f || b.pitch[best] <= 0.0f)
                b.pitch[best] = want[j];
        }
    }
    const float glide = glideSeconds(p[kCombGlide]);
    const float k = glide > 0.0f ? 1.0f - std::exp(-3.0f * n / (glide * kFs)) : 1.0f;
    const float feedStep = static_cast<float>(n) / (0.01f * kFs); // 10 ms in or out
    int on = 0;
    for (int v = 0; v < kCombVoices; v++)
        on += b.on[v];
    const float gainTo = 1.0f / std::sqrt(static_cast<float>(on > 0 ? on : 1));
    const float gain0 = b.gain > 0.0f ? b.gain : gainTo;
    b.gain = gain0 + (gainTo - gain0) * 0.3f;

    const float sign = p[kCombType] > 0.5f ? -1.0f : 1.0f;
    const float fb = combFeedback(p);
    const float damp = 1.0f - std::exp(-kTwoPi * lerpLog(20000.0f, 800.0f, p[kCombDamp]) / kFs);
    const float level = combLevel(fb);
    const float mix = p[kCombMix] / 127.0f;
    const uint32_t start = e.writeIdx;
    float* x[2] = { l, r };
    float wet[2][128];
    const uint32_t m = n > 128 ? 128 : n;
    for (int c = 0; c < 2; c++)
        for (uint32_t i = 0; i < m; i++)
            wet[c][i] = 0.0f;
    for (int v = 0; v < kCombVoices; v++)
    {
        const float feedTo = b.on[v] ? 1.0f : 0.0f;
        const float feed0 = b.feed[v];
        b.feed[v] = feed0 < feedTo ? std::min(feedTo, feed0 + feedStep) : std::max(feedTo, feed0 - feedStep);
        if (b.pitch[v] <= 0.0f || b.asleep[v])
            continue; // never played, or rung out
        float peak = 0.0f;
        b.pitch[v] += (b.target[v] - b.pitch[v]) * k;
        const float d = clampf(kFs / std::exp2(b.pitch[v]), 2.0f, static_cast<float>(kDelayLength) - 2.0f);
        for (int c = 0; c < (r ? 2 : 1); c++)
        {
            float* line = v == 0 ? e.delay + c * kDelayLength : b.line[v - 1][c];
            float& lp = b.lp[v][c];
            uint32_t w = start;
            for (uint32_t i = 0; i < m; i++, w++)
            {
                const uint32_t wi = w & (kDelayLength - 1);
                float rp = static_cast<float>(wi) - d;
                if (rp < 0.0f)
                    rp += static_cast<float>(kDelayLength);
                const uint32_t i0 = static_cast<uint32_t>(rp), i1 = (i0 + 1u) & (kDelayLength - 1);
                const float fr = rp - static_cast<float>(i0);
                const float feed = feed0 + (b.feed[v] - feed0) * (static_cast<float>(i) / m);
                lp += damp * (line[i0] * (1.0f - fr) + line[i1] * fr - lp);
                const float y = softTanh(feed * x[c][i] + sign * fb * lp);
                line[wi] = y;
                wet[c][i] += y;
                peak = std::max(peak, std::fabs(y));
            }
        }
        if (!b.on[v] && b.feed[v] <= 0.0f && peak < 1e-5f)
        {
            b.asleep[v] = 1;
            float* lines[2] = { v == 0 ? e.delay : b.line[v - 1][0], v == 0 ? e.delay + kDelayLength : b.line[v - 1][1] };
            for (float* ln : lines)
                std::memset(ln, 0, kDelayLength * sizeof(float));
        }
    }
    for (int c = 0; c < (r ? 2 : 1); c++)
    {
        for (uint32_t i = 0; i < m; i++)
        {
            const float g = (gain0 + (b.gain - gain0) * (static_cast<float>(i) / m)) * level;
            x[c][i] += (wet[c][i] * g - x[c][i]) * mix;
        }
    }
    e.writeIdx = start + m;
}

// Feedback comb on the slot's delay line: Comb+ peaks at the frequency and its harmonics, Comb-
// (inverted feedback) at the odd ones, an octave lower and hollow. Damp darkens the repeats.
void runComb(State& e, float* l, float* r, uint32_t n)
{
    if (!e.delay)
        return;
    const float* p = e.param;
    const int poly = static_cast<int>(p[kCombPoly]);
    if (e.comb && p[kCombChannel] > 0.5f && poly > 1)
    {
        runCombPoly(e, l, r, n, poly);
        return;
    }
    const float sign = p[kCombType] > 0.5f ? -1.0f : 1.0f;
    followNote(e, p[kCombChannel]);
    if (e.noteHz > 0.0f)
        e.glideHz = glideTo(e.glideHz, e.noteHz, glideSeconds(p[kCombGlide]), n);
    const float hz = (p[kCombChannel] > 0.5f && e.glideHz > 0.0f)
                       ? clampf(e.glideHz, 45.0f, 5000.0f)
                       : 45.0f * std::pow(110.0f, p[kCombFreq] / 127.0f); // 45 Hz .. 5 kHz
    const float d = clampf(kFs / hz, 2.0f, static_cast<float>(kDelayLength) - 2.0f);
    const float fb = combFeedback(p);
    const float damp = 1.0f - std::exp(-kTwoPi * lerpLog(20000.0f, 800.0f, p[kCombDamp]) / kFs);
    const float level = combLevel(fb); // the peaks grow as 1 / (1 - fb)
    const float mix = p[kCombMix] / 127.0f;
    const uint32_t start = e.writeIdx;
    for (int c = 0; c < (r ? 2 : 1); c++)
    {
        float* x = c ? r : l;
        float* line = e.delay + c * kDelayLength;
        uint32_t w = start;
        for (uint32_t i = 0; i < n; i++, w++)
        {
            const uint32_t wi = w & (kDelayLength - 1);
            float rp = static_cast<float>(wi) - d;
            if (rp < 0.0f)
                rp += static_cast<float>(kDelayLength);
            const uint32_t i0 = static_cast<uint32_t>(rp), i1 = (i0 + 1u) & (kDelayLength - 1);
            const float fr = rp - static_cast<float>(i0);
            const float echo = line[i0] * (1.0f - fr) + line[i1] * fr;
            e.lp[c] += damp * (echo - e.lp[c]);
            const float in = x[i];
            const float y = softTanh(in + sign * fb * e.lp[c]);
            line[wi] = y;
            x[i] = in + (y * level - in) * mix;
        }
    }
    e.writeIdx = start + n;
}

} // namespace

int noteRelativeParam(const Slot& slot, int* zero)
{
    if (zero)
        *zero = slot.type == kCrush ? 1 : 64;
    if (slot.type == kCrush && slot.params[kCrushChannel] > 0)
        return kCrushRate;
    if (slot.type == kFilter && slot.params[kFilterChannel] > 0)
        return kFilterCutoff;
    if (slot.type == kRingMod && slot.params[kRingChannel] > 0 && slot.params[kRingSource] < 3)
        return kRingFreq;
    if (slot.type == kShifter && slot.params[kShifterChannel] > 0)
    {
        if (zero)
            *zero = 0;
        return kShifterPitch;
    }
    return kParams;
}

const Desc& describe(Type type)
{
    return kDescs[type < kTypeCount ? type : kOff];
}

void setDefaults(Slot& slot, Type type)
{
    const Desc& d = describe(type);
    slot.type = type < kTypeCount ? type : kOff;
    for (int i = 0; i < kParams; i++)
    {
        slot.params[i] = i < d.count ? d.p[i].def : 0;
    }
}

// CE-CC: TwinBand (ported from the TwinBand plugin). Per side a high pass, then a low pass (TPT
// state-variable filters, one or two each for 12 or 24 dB/oct), their cutoffs swept by four LFOs
// between each one's MIN and MAX on a log scale. The cutoffs move every 32 samples.
// e.ap[side]: the filters' states, [stage * 2 + 0/1] (HP stages 0-1, LP stages 2-3).
float twinLfo01(const lfo::Run& run, int shape, float offset)
{
    float ph = run.phase + offset;
    ph -= std::floor(ph);
    switch (shape)
    {
        case 1: return ph < 0.5f ? 2.0f * ph : 2.0f - 2.0f * ph;                  // triangle
        case 2: return 0.5f + 0.5f * lfo::value(run, lfo::kMeander);              // smooth random
        default: return 0.5f - 0.5f * std::cos(6.2831853f * ph);                 // sine from MIN
    }
}

void runTwinBand(State& e, float* l, float* r, uint32_t n)
{
    const float* p = e.param;
    const int shape = static_cast<int>(p[kTwinShape]);
    const bool steep = p[kTwinSlope] >= 0.5f;
    const float mix = p[kTwinMix] / 127.0f;
    const float phase = p[kTwinPhase] / 127.0f;
    static const float q12[2] = { 0.70710678f, 0.70710678f }, q24[2] = { 0.54119610f, 1.30656296f };
    const float* q = steep ? q24 : q12;
    constexpr uint32_t kChunk = 32;

    for (uint32_t at = 0; at < n; at += kChunk)
    {
        const uint32_t len = std::min(kChunk, n - at);
        float cut[4];
        for (int i = 0; i < 4; i++)
        {
            const float lo = p[kTwinLhpMin + 2 * i], hi = p[kTwinLhpMin + 2 * i + 1];
            const float v = twinLfo01(e.twin[i], shape, i >= 2 ? phase : 0.0f);
            cut[i] = std::min(hzOf(lo + (hi - lo) * v), 0.45f * kFs);
            lfo::advance(e.twin[i], lfo::hz(static_cast<int>(p[kTwinLhpRate + i])) * len / kFs, e.twinSeed[i]);
        }
        for (int side = 0; side < (r ? 2 : 1); side++)
        {
            float* x = (side ? r : l) + at;
            const float hpHz = std::min(cut[side * 2], cut[side * 2 + 1]);
            const float lpHz = std::max(cut[side * 2], cut[side * 2 + 1]);
            float a[4][3]; // per stage: a1, a2, a3 (k folded into the high pass's output)
            float k[4];
            const int stages = steep ? 2 : 1;
            for (int s = 0; s < stages; s++)
            {
                for (int which = 0; which < 2; which++)
                {
                    const int idx = which * 2 + s;
                    const float g = std::tan(3.14159265f * (which ? lpHz : hpHz) / kFs);
                    k[idx] = 1.0f / q[s];
                    a[idx][0] = 1.0f / (1.0f + g * (g + k[idx]));
                    a[idx][1] = g * a[idx][0];
                    a[idx][2] = g * a[idx][1];
                }
            }
            float* st = e.ap[side];
            for (uint32_t i = 0; i < len; i++)
            {
                const float dry = x[i];
                float y = dry;
                for (int which = 0; which < 2; which++)
                {
                    for (int s = 0; s < stages; s++)
                    {
                        const int idx = which * 2 + s;
                        float& ic1 = st[idx * 2];
                        float& ic2 = st[idx * 2 + 1];
                        const float v3 = y - ic2;
                        const float v1 = a[idx][0] * ic1 + a[idx][1] * v3;
                        const float v2 = ic2 + a[idx][1] * ic1 + a[idx][2] * v3;
                        ic1 = 2.0f * v1 - ic1;
                        ic2 = 2.0f * v2 - ic2;
                        y = which ? v2 : y - k[idx] * v1 - v2; // low pass : high pass
                    }
                }
                x[i] = dry + (y - dry) * mix;
            }
        }
    }
}

#if CE_VOCODER // on ice (insertFx.h kVocoderEnabled): set both to bring it back
// CE-CC: the vocoder. 16 bands from 110 Hz to 7.5 kHz. The channel's sound (the modulator, as mono)
// is split into them and each band's level followed; the carrier, from a sidechain bus, is split the
// same way (FORMANT semitones up or down) and each of its bands sent out at the modulator's level for
// it. SIBILANT adds the modulator's highs back, so S and T sounds stay clear. All its state lives in
// the slot's delay line (reset() clears it):
namespace vocoder
{
constexpr int kCoefA = 0;    // the modulator's bands: a1, a2, a3, k
constexpr int kCoefC = 64;   // the carrier's
constexpr int kStateA = 128; // per band ic1, ic2
constexpr int kStateC = 160; // per side and band ic1, ic2
constexpr int kEnv = 224;
constexpr int kHiss = 240;   // the sibilance high pass's states (2)
constexpr int kSize = 244;
static_assert(kSize <= 2 * kDelayLength, "the vocoder's state fits the slot's delay line");

void setBand(float* c, float hz, float q)
{
    const float g = std::tan(3.14159265f * clampf(hz, 20.0f, 0.45f * kFs) / kFs);
    const float k = 1.0f / q;
    c[0] = 1.0f / (1.0f + g * (g + k));
    c[1] = g * c[0];
    c[2] = g * c[1];
    c[3] = k;
}

// One TPT state-variable band pass, unity at its centre.
inline float band(const float* c, float* s, float x)
{
    const float v3 = x - s[1];
    const float v1 = c[0] * s[0] + c[1] * v3;
    const float v2 = s[1] + c[1] * s[0] + c[2] * v3;
    s[0] = 2.0f * v1 - s[0];
    s[1] = 2.0f * v2 - s[1];
    return c[3] * v1;
}
} // namespace vocoder

void runVocoder(State& e, float* l, float* r, uint32_t n)
{
    using namespace vocoder;
    float* m = e.delay;
    const int bus = static_cast<int>(e.param[kVocoderCarrier]);
    const float* cl = sidechain::left(bus);
    const float* cr = sidechain::right(bus);
    if (m == nullptr || n > static_cast<uint32_t>(sidechain::kBlock))
        return;

    // the bands, set up again when the parameters change (prepare() zeroes e.count)
    const float q = 1.5f + 10.5f * (1.0f - e.param[kVocoderWidth] / 127.0f); // narrow: Q 12
    const float shift = std::exp2(e.param[kVocoderFormant] / 12.0f);
    if (e.count == 0)
    {
        for (int b = 0; b < kVocoderBands; b++)
        {
            const float hz = 110.0f * std::pow(68.18f, b / 15.0f); // 110 Hz .. 7.5 kHz
            setBand(&m[kCoefA + 4 * b], hz, q);
            setBand(&m[kCoefC + 4 * b], hz * shift, q);
        }
        e.count = 1;
    }
    const float att = coefFromMs(lerpLog(0.5f, 60.0f, e.param[kVocoderAttack]));
    const float rel = coefFromMs(lerpLog(5.0f, 800.0f, e.param[kVocoderRelease]));
    const float sib = e.param[kVocoderSibilant] / 127.0f;
    const float gain = dbToGain(e.param[kVocoderGain]) * 2.0f * std::sqrt(q); // narrower bands, less level
    const float mix = e.param[kVocoderMix] / 127.0f;
    const float hissA = std::exp(-kTwoPi * 4500.0f / kFs);
    const bool stereo = r != nullptr;

    for (uint32_t i = 0; i < n; i++)
    {
        const float dryL = l[i], dryR = stereo ? r[i] : dryL;
        const float mod = 0.5f * (dryL + dryR);
        const float carL = cl ? cl[i] : 0.0f;
        const float carR = cl ? cr[i] : 0.0f;
        float outL = 0.0f, outR = 0.0f;
        for (int b = 0; b < kVocoderBands; b++)
        {
            const float a = std::fabs(band(&m[kCoefA + 4 * b], &m[kStateA + 2 * b], mod));
            float& env = m[kEnv + b];
            const float c = a > env ? att : rel;
            env = c * env + (1.0f - c) * a;
            const float* cc = &m[kCoefC + 4 * b];
            outL += env * band(cc, &m[kStateC + 2 * b], stereo ? carL : 0.5f * (carL + carR));
            if (stereo)
                outR += env * band(cc, &m[kStateC + 2 * kVocoderBands + 2 * b], carR);
        }
        // the highs of the modulator (two one-pole high passes)
        float& h1 = m[kHiss];
        float& h2 = m[kHiss + 1];
        h1 = hissA * h1 + (1.0f - hissA) * mod;
        const float x1 = mod - h1;
        h2 = hissA * h2 + (1.0f - hissA) * x1;
        const float hiss = (x1 - h2) * sib;

        const float wetL = outL * gain + hiss;
        const float wetR = (stereo ? outR : outL) * gain + hiss;
        l[i] = dryL + (wetL - dryL) * mix;
        if (stereo)
            r[i] = dryR + (wetR - dryR) * mix;
    }
}
#endif // CE_VOCODER

namespace
{
// Noise Rect, after a SynthEdit patch: the wave's bottom half passes; above THRESH it is multiplied by
// rectified white noise (AMOUNT blends that in), then a DC blocker takes out the offset it leaves.
// Ring Mod: the sound times a carrier. Internal: a sine, triangle or square at FREQ (the right side's
// up to half an octave higher with SPREAD); SC1-SC3: the bus's last block, sample by sample (the
// sidechain is a block late, like the compressors' and the Vocoder's), silence while nothing is sent.
// CE-CC 1.1.69: a noise gate. The detector (peak, 10 ms fall) listens to the channel or a sidechain
// bus; it opens above THRESH and closes once the level has stayed 6 dB under it for HOLD. The gain
// moves at ATTACK and RELEASE between 1 and RANGE. State: env the detector, env2 the gain, hold[0]
// open, count the hold left in samples.
void runNoiseGate(State& e, float* l, float* r, uint32_t n)
{
    const float* p = e.param;
    const float open = dbToGain(p[kNGateThresh]), close = open * 0.5f;
    const float floor = p[kNGateRange] <= -79.5f ? 0.0f : dbToGain(p[kNGateRange]);
    const float ca = coefFromMs(lerpLog(0.05f, 50.0f, p[kNGateAttack]));
    const float cr = coefFromMs(lerpLog(5.0f, 2000.0f, p[kNGateRelease]));
    const uint32_t holdN = static_cast<uint32_t>(0.5f * kFs * p[kNGateHold] / 127.0f); // up to 500 ms
    const float fall = coefFromMs(10.0f);

    const int scBus = static_cast<int>(p[kNGateSidechain]) - 1;
    const float* scL = nullptr;
    const float* scR = nullptr;
    static const float kSilence[sidechain::kBlock] = {};
    if (scBus >= 0)
    {
        scL = sidechain::left(scBus);
        scR = sidechain::right(scBus);
        if (scL == nullptr || n > static_cast<uint32_t>(sidechain::kBlock))
            scL = scR = kSilence;
    }

    float lowest = 1.0f;
    for (uint32_t i = 0; i < n; i++)
    {
        const float dl = scL ? scL[i] : l[i];
        const float dr = scL ? scR[i] : (r ? r[i] : dl);
        const float level = std::max(std::fabs(dl), std::fabs(dr));
        e.env = level > e.env ? level : fall * e.env + (1.0f - fall) * level;
        if (e.env > open)
        {
            e.hold[0] = 1.0f;
            e.count = holdN;
        }
        else if (e.count > 0)
            e.count--;
        else if (e.env < close)
            e.hold[0] = 0.0f;

        const float target = e.hold[0] > 0.5f ? 1.0f : floor;
        const float c = target > e.env2 ? ca : cr;
        e.env2 = c * e.env2 + (1.0f - c) * target;
        l[i] *= e.env2;
        if (r)
            r[i] *= e.env2;
        lowest = std::min(lowest, e.env2);
    }
    const float grDb = std::min(80.0f, -6.0206f * fastLog2(std::max(lowest, 1e-4f)));
    e.gainReductionDb = e.gainReductionDb * 0.8f + grDb * 0.2f;
}

void runRingMod(State& e, float* l, float* r, uint32_t n)
{
    const float* p = e.param;
    const int source = static_cast<int>(p[kRingSource]);
    const float level = dbToGain(p[kRingLevel]), mix = p[kRingMix] / 127.0f;
    float* ch[2] = { l, r };
    if (source >= 3)
    {
        const int bus = source - 3;
        const float* cl = sidechain::left(bus);
        const float* cr = sidechain::right(bus);
        if (n > static_cast<uint32_t>(sidechain::kBlock))
            return;
        for (int c = 0; c < 2; c++)
        {
            float* x = ch[c];
            if (x == nullptr)
                continue;
            const float* car = c == 0 || cr == nullptr ? cl : cr;
            for (uint32_t i = 0; i < n; i++)
            {
                const float wet = car != nullptr ? x[i] * car[i] * 2.0f : 0.0f; // a bus at -6 dB keeps the level
                x[i] = mix * wet * level + (1.0f - mix) * x[i];
            }
        }
        return;
    }
    const float noteHz = noteRelativeHz(e, p[kRingChannel], p[kRingGlide], p[kRingFreq], n);
    const float hz = noteHz > 0.0f ? clampf(noteHz, 20.0f, 0.45f * kFs) : hzOf(p[kRingFreq]);
    const float inc[2] = { hz / kFs, hz * std::exp2(0.5f * p[kRingSpread] / 127.0f) / kFs };
    float phase[2] = { e.hold[0], e.hold[1] };
    for (int c = 0; c < 2; c++)
    {
        float* x = ch[c];
        if (x == nullptr)
            continue;
        float ph = phase[c];
        for (uint32_t i = 0; i < n; i++)
        {
            float car;
            if (source == 0)
                car = fastSine(ph);
            else if (source == 1)
                car = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph;
            else
                car = ph < 0.5f ? 1.0f : -1.0f;
            ph += inc[c];
            ph -= ph >= 1.0f ? 1.0f : 0.0f;
            x[i] = mix * x[i] * car * level + (1.0f - mix) * x[i];
        }
        phase[c] = ph;
    }
    // a mono channel: the right side's phase follows the left's, ready if it turns stereo
    e.hold[0] = phase[0];
    e.hold[1] = r != nullptr ? phase[1] : phase[0];
}

void runNoiseRect(State& e, float* l, float* r, uint32_t n)
{
    const float* p = e.param;
    const float amount = p[kNoiseRectAmount] / 127.0f, thr = 0.5f * p[kNoiseRectThreshold] / 127.0f;
    const float level = dbToGain(p[kNoiseRectLevel]), mix = p[kNoiseRectMix] / 127.0f;
    const float a = 1.0f - std::exp(-kTwoPi * lerpLog(400.0f, 20000.0f, p[kNoiseRectTone]) / kFs);
    const float norm = std::sqrt((2.0f - a) / a); // the low-passed noise back to white's level
    constexpr float kDcPole = 0.9986f;            // about 10 Hz
    float* ch[2] = { l, r };
    for (int c = 0; c < 2; c++)
    {
        float* x = ch[c];
        if (x == nullptr)
            continue;
        float noise = e.lp[c], x1 = e.hp[c], y1 = e.hold[c];
        for (uint32_t i = 0; i < n; i++)
        {
            const float in = x[i];
            float y = in;
            noise += a * (lfo::random(e.count) - noise);
            if (in > thr)
            {
                const float rect = std::min(2.0f, std::fabs(noise) * norm);
                y = thr + (in - thr) * (1.0f - amount + amount * rect);
            }
            const float blocked = y - x1 + kDcPole * y1;
            x1 = y;
            y1 = blocked;
            x[i] = mix * blocked * level + (1.0f - mix) * in;
        }
        e.lp[c] = noise;
        e.hp[c] = x1;
        e.hold[c] = y1;
    }
}

// Disperser: up to 96 2nd-order all-passes in a row per side; coefficients (prepare) and states on the
// delay line.
void runDisperser(State& e, float* l, float* r, uint32_t n)
{
    if (e.delay == nullptr)
        return;
    const int stages = static_cast<int>(e.param[kDisperserStages]);
    const float mix = e.param[kDisperserMix] / 127.0f;
    const float* co = e.delay;
    float* ch[2] = { l, r };
    for (int c = 0; c < 2; c++)
    {
        float* x = ch[c];
        if (x == nullptr)
            continue;
        float* z = e.delay + 2 * kDisperserMaxStages + c * 2 * kDisperserMaxStages;
        for (uint32_t i = 0; i < n; i++)
        {
            const float in = x[i];
            float v = in;
            for (int s = 0; s < stages; s++)
            {
                const float a1 = co[2 * s], a2 = co[2 * s + 1];
                float* zs = z + 2 * s;
                const float y = a2 * v + zs[0];
                zs[0] = a1 * (v - y) + zs[1];
                zs[1] = v - a2 * y;
                v = y;
            }
            x[i] = mix * v + (1.0f - mix) * in;
        }
    }
}

// The Trance Gate: the step under the song's position (songClock), its level from the pattern, eased
// in and out by ATTACK and RELEASE.
// CE-CC 1.1.80: open[] each step's open length in steps (0: off), its LEN times WIDTH: longer than a
// step it holds on into the next (a tie), until a later step takes over. reach: the longest, rounded up.
inline float gateTarget(const float* open, int reach, int step, int length, float frac, float accent)
{
    for (int back = 0; back <= reach; back++)
    {
        const int s = step - back;
        if (s < 0)
            break;
        const int idx = s % length;
        if (open[idx] <= 0.0f)
            continue;
        if (frac + back >= open[idx])
            return 0.0f; // the latest on step has closed
        return idx % 4 == 0 ? 1.0f : accent;
    }
    return 0.0f;
}

// CE-CC 1.1.78: Wilter with CH and POLY above 1: the 32 peaks shared, each voice min(HARMS, 32 / POLY)
// at peaks of its own, set again every block (the notes, GLIDE and the settings all move them). The
// voices as Comb's: a held note keeps its voice, a new one takes the nearest free voice and slides
// there; a let-go voice stops taking the input and rings out; with no note held the last ones stay.
// Its state after the peaks' (the delay line: peaks, filter states, then this).
struct WilterVoices
{
    float on[kWaveMaxVoices], target[kWaveMaxVoices], pitch[kWaveMaxVoices], feed[kWaveMaxVoices];
    float makeup[kWaveMaxVoices], asleep[kWaveMaxVoices], gain;
    float polyLast; // the last block ran polyphonic: the one-note peaks must be set again
};
constexpr int kWilterVoicesAt = 4 * kWaveMaxHarms + 2 * 2 * kWaveMaxHarms;
static_assert((kWilterVoicesAt + sizeof(WilterVoices) / sizeof(float)) <= 2 * kDelayLength, "in the delay line");

// CE-CC 1.1.92: Wilter's FEEDBK: the peaks' sum (soft clipped) back into their input a sample later,
// each pass round sharpening them, near the top ringing on by themselves; the wet level comes down as
// they grow (at 0: none, as before)
inline float wilterFeedback(const float* p)
{
    return 1.0f - std::exp2(-5.64f * p[kWaveFeedback] / 127.0f); // 0 .. 0.98, the ring time growing evenly
}

// and the wet level, down as the peaks grow (less than their growth: a drum loop comes out about 3 dB louder at the top)
inline float wilterLevel(float fbk)
{
    return std::pow(1.0f - fbk, 0.45f);
}

void runWilterPoly(State& e, float* l, float* r, uint32_t n, int poly)
{
    const float* p = e.param;
    float* c = e.delay;
    WilterVoices& w = *reinterpret_cast<WilterVoices*>(e.delay + kWilterVoicesAt);
    w.polyLast = 1.0f;
    const int per = std::min(static_cast<int>(p[kWaveHarms]), kWaveMaxHarms / poly);

    float hz[kWaveMaxVoices];
    const int count = notebus::heldNotes(static_cast<int>(p[kWaveChannel]), hz, poly);
    if (count > 0)
    {
        float want[kWaveMaxVoices];
        bool placed[kWaveMaxVoices] = {};
        for (int j = 0; j < count; j++)
            want[j] = std::log2(clampf(hz[j], 20.0f, 10000.0f));
        for (int v = 0; v < kWaveMaxVoices; v++)
        {
            if (w.on[v] < 0.5f)
                continue;
            w.on[v] = 0.0f;
            for (int j = 0; j < count && v < poly; j++)
            {
                if (!placed[j] && std::fabs(want[j] - w.target[v]) < 1e-4f)
                {
                    placed[j] = true;
                    w.on[v] = 1.0f;
                    break;
                }
            }
        }
        for (int j = 0; j < count; j++)
        {
            if (placed[j])
                continue;
            int best = -1;
            float bestDist = 1e9f;
            for (int v = 0; v < poly; v++)
            {
                if (w.on[v] > 0.5f)
                    continue;
                const float d = w.pitch[v] > 0.0f ? std::fabs(w.pitch[v] - want[j]) : 1e6f;
                if (d < bestDist)
                {
                    bestDist = d;
                    best = v;
                }
            }
            if (best < 0)
                break;
            w.on[best] = 1.0f;
            w.asleep[best] = 0.0f;
            w.target[best] = want[j];
            if (p[kWaveGlide] < 0.5f || w.pitch[best] <= 0.0f)
                w.pitch[best] = want[j];
        }
    }
    const float glide = glideSeconds(p[kWaveGlide]);
    const float k = glide > 0.0f ? 1.0f - std::exp(-3.0f * n / (glide * kFs)) : 1.0f;
    const float feedStep = static_cast<float>(n) / (0.01f * kFs);
    int on = 0;
    for (int v = 0; v < kWaveMaxVoices; v++)
        on += w.on[v] > 0.5f;
    const float gainTo = 1.0f / std::sqrt(static_cast<float>(on > 0 ? on : 1));
    const float gain0 = w.gain > 0.0f ? w.gain : gainTo;
    w.gain = gain0 + (gainTo - gain0) * 0.3f;
    float feed0[kWaveMaxVoices];
    bool run[kWaveMaxVoices];
    for (int v = 0; v < kWaveMaxVoices; v++)
    {
        feed0[v] = w.feed[v];
        const float to = w.on[v] > 0.5f ? 1.0f : 0.0f;
        w.feed[v] = feed0[v] < to ? std::min(to, feed0[v] + feedStep) : std::max(to, feed0[v] - feedStep);
        run[v] = v < poly && w.pitch[v] > 0.0f && w.asleep[v] < 0.5f;
        if (!run[v])
            continue;
        w.pitch[v] += (w.target[v] - w.pitch[v]) * k;
        w.makeup[v] = wavePeaks(p, c, v * per, per, std::exp2(w.pitch[v]), per);
    }

    const float fbk = wilterFeedback(p);
    const float mix = p[kWaveMix] / 127.0f, level = dbToGain(p[kWaveLevel]) * wilterLevel(fbk);
    float* ch[2] = { l, r };
    float peak[kWaveMaxVoices] = {};
    for (int s = 0; s < 2; s++)
    {
        float* x = ch[s];
        if (x == nullptr)
            continue;
        float* z = e.delay + 4 * kWaveMaxHarms + s * 2 * kWaveMaxHarms;
        for (uint32_t i = 0; i < n; i++)
        {
            const float t = static_cast<float>(i) / n;
            const float in = x[i];
            const float back = fbk > 0.0f ? fbk * softTanh(e.fb[s]) : 0.0f;
            float y = 0.0f, raw = 0.0f;
            for (int v = 0; v < poly; v++)
            {
                if (!run[v])
                    continue;
                const float vin = (in + back) * (feed0[v] + (w.feed[v] - feed0[v]) * t);
                float yv = 0.0f;
                for (int q = v * per; q < (v + 1) * per; q++)
                {
                    const float* h = c + 4 * q;
                    if (h[3] <= 0.0f)
                        continue;
                    float* zk = z + 2 * q;
                    const float bp = h[0] * vin + zk[0];
                    zk[0] = -h[1] * bp + zk[1];
                    zk[1] = -h[0] * vin - h[2] * bp;
                    yv += h[3] * bp;
                }
                raw += yv;
                yv *= w.makeup[v];
                peak[v] = std::max(peak[v], std::fabs(yv));
                y += yv;
            }
            e.fb[s] = raw;
            const float g = (gain0 + (w.gain - gain0) * t) * level * mix;
            x[i] = g * y + (1.0f - mix) * in;
        }
    }
    for (int v = 0; v < poly; v++) // let go and rung out: rest until a new note
    {
        if (run[v] && w.on[v] < 0.5f && w.feed[v] <= 0.0f && peak[v] < 1e-5f)
        {
            w.asleep[v] = 1.0f;
            for (int s = 0; s < 2; s++)
                std::memset(e.delay + 4 * kWaveMaxHarms + s * 2 * kWaveMaxHarms + 2 * v * per, 0,
                            2 * per * sizeof(float));
        }
    }
}

void runWaveFilter(State& e, float* l, float* r, uint32_t n)
{
    if (e.delay == nullptr)
        return;
    const int poly = static_cast<int>(e.param[kWavePoly]);
    if (e.param[kWaveChannel] > 0.5f && poly > 1)
    {
        runWilterPoly(e, l, r, n, poly);
        return;
    }
    WilterVoices& w = *reinterpret_cast<WilterVoices*>(e.delay + kWilterVoicesAt);
    if (w.polyLast > 0.5f)
    {
        w.polyLast = 0.0f;
        std::memset(e.delay + 4 * kWaveMaxHarms, 0, 2 * 2 * kWaveMaxHarms * sizeof(float));
        prepareWaveFilter(e);
    }
    followNote(e, e.param[kWaveChannel]);
    if (e.param[kWaveChannel] > 0.5f && e.noteHz > 0.0f && e.glideHz != e.noteHz)
    {
        // a new note (or still sliding to it, GLIDE): the peaks move to its harmonics
        e.glideHz = glideTo(e.glideHz, e.noteHz, glideSeconds(e.param[kWaveGlide]), n);
        prepareWaveFilter(e);
    }
    const float* c = e.delay;
    const float fbk = wilterFeedback(e.param);
    const float mix = e.param[kWaveMix] / 127.0f, gain = e.gain * mix * wilterLevel(fbk);
    const int harms = static_cast<int>(e.param[kWaveHarms]);
    float* ch[2] = { l, r };
    for (int s = 0; s < 2; s++)
    {
        float* x = ch[s];
        if (x == nullptr)
            continue;
        float* z = e.delay + 4 * kWaveMaxHarms + s * 2 * kWaveMaxHarms;
        float& back = e.fb[s];
        for (uint32_t i = 0; i < n; i++)
        {
            const float in = x[i];
            const float u = fbk > 0.0f ? in + fbk * softTanh(back) : in;
            float y = 0.0f;
            for (int k = 0; k < harms; k++)
            {
                const float* h = c + 4 * k;
                if (h[3] <= 0.0f)
                    continue;
                float* zk = z + 2 * k;
                const float v = h[0] * u + zk[0];
                zk[0] = -h[1] * v + zk[1];
                zk[1] = -h[0] * u - h[2] * v;
                y += h[3] * v;
            }
            back = y;
            x[i] = gain * y + (1.0f - mix) * in;
        }
    }
}

void runGate(State& e, float* l, float* r, uint32_t n)
{
    const float* p = e.param;
    const uint16_t mask = gateMask(e.p);
    const float rowsPerStep = kGateRowsPerStep[static_cast<int>(p[kGateRate])];
    const int length = static_cast<int>(p[kGateLength]);
    const float width = std::max(0.05f, p[kGateWidth] / 127.0f); // CE-CC 1.1.80: up to 4 steps
    float open[16];
    float longest = 0.0f;
    for (int k = 0; k < 16; k++)
    {
        open[k] = (mask >> k & 1u) ? kGateLenSteps[gateStepLength(e.p, k)] * width : 0.0f;
        longest = std::max(longest, open[k]);
    }
    const int reach = static_cast<int>(std::ceil(longest));
    const float atk = p[kGateAttack] / 127.0f, rel = p[kGateRelease] / 127.0f;
    const float attack = coefFromMs(0.1f + 30.0f * atk * atk), release = coefFromMs(1.0f + 300.0f * rel * rel);
    const float depth = p[kGateDepth] / 127.0f, accent = p[kGateAccent] / 127.0f;
    const float swing = 0.45f * p[kGateSwing] / 127.0f;
    const int shift = static_cast<int>(p[kGateShift]);
    float start = songclock::row() / rowsPerStep;
    const float perSample = songclock::rowsPerSample() / rowsPerStep;
    // CE-CC 1.1.79: with CH, open only while a note is held there, the pattern from step 1 at each new
    // note (its own count of rows, so the song's jumps and loops don't move it)
    bool on = true;
    const int channel = static_cast<int>(p[kGateChannel]);
    if (channel > 0)
    {
        const uint32_t press = notebus::newestPress(channel);
        if (press != 0 && press != e.count)
        {
            e.count = press;
            e.hold[0] = 0.0f;
        }
        on = press != 0;
        start = e.hold[0] / rowsPerStep;
        e.hold[0] = std::fmod(e.hold[0] + songclock::rowsPerSample() * n, 16384.0f);
    }

    float envL = e.env, envR = e.env2;
    for (uint32_t i = 0; i < n; i++)
    {
        const float pos = start + perSample * i;
        const float pair = std::floor(pos * 0.5f), inPair = pos - 2.0f * pair;
        const bool second = inPair >= 1.0f + swing;
        const float frac = second ? (inPair - 1.0f - swing) / (1.0f - swing) : inPair / (1.0f + swing);
        const int step = 2 * static_cast<int>(pair) + (second ? 1 : 0);

        const float tl = on ? gateTarget(open, reach, step, length, frac, accent) : 0.0f;
        envL = tl + (tl > envL ? attack : release) * (envL - tl);
        l[i] *= 1.0f - depth + depth * envL;
        if (r != nullptr)
        {
            const float tr = shift == 0 || !on ? tl : gateTarget(open, reach, step - shift, length, frac, accent);
            envR = tr + (tr > envR ? attack : release) * (envR - tr);
            r[i] *= 1.0f - depth + depth * envR;
        }
    }
    e.env = envL;
    e.env2 = envR;
}

// CE-CC 1.1.79: Loopr. The input goes into the buffer (a ring) all the time it doesn't play, so the
// frames before a loop's start are there for its seam. 1.1.81: PLAY starts a new loop at that moment:
// it records on from there until it has LENGTH, and plays from the start meanwhile (at 1x that is the
// input itself, then it repeats). Its run state is on the slot's delay line.
struct LooprRun
{
    uint32_t write;   // the frame the input goes to next
    uint32_t filled;  // frames recorded (up to kLoopFrames): the rest of the buffer is silence
    uint32_t start;   // the loop's first frame: where PLAY came on
    uint32_t taken;   // frames recorded since (up to length: then it stops recording)
    uint32_t length;  // LENGTH in frames
    uint32_t press;   // the newest note's press (CH)
    float ideal;      // TAPE: where it would play had the whole loop been there from the start
    float pos;        // TAPE: where it plays; SHIFT: the loop's own clock
    float phase[2], anchor[2]; // SHIFT: the two read heads
    float rate;       // log2 of the speed, sliding to PITCH's
    float wet;        // the loop's share (PLAY's 5 ms ramp)
    float duck;       // RETRIG: the loop dips for 2 ms around the jump
    float ramp;       // TAPE: back in time after a roll: faded in
    uint8_t playing, jump, rolling;
    float span;       // CE-CC 1.1.92: the loop's length to the fraction of a frame (NOTE's period); length its ceiling
};
static_assert(sizeof(LooprRun) <= 2 * kDelayLength * sizeof(float), "on the delay line");
constexpr int kLoopFade = 220;          // 5 ms: the seam's crossfade
constexpr float kLoopEdge = 88.0f;      // 2 ms: a roll's fade at either end
constexpr float kLoopGrain = 1764.0f;   // SHIFT's grains: 40 ms
constexpr float kMidiC4Hz = 261.6256f;  // MIDI note 60 plays the loop as recorded

// frame i, or silence where nothing has been recorded (a buffer fresh from the pool holds another's)
inline int16_t recorded(const LoopBuffer& b, const LooprRun& s, int i, int c)
{
    const uint32_t behind = (s.write + kLoopFrames - static_cast<uint32_t>(i) - 1) % kLoopFrames; // 0: the newest
    return behind < s.filled ? b.frame[i][c] : 0;
}

inline void loopFrame(const LoopBuffer& b, const LooprRun& s, float at, float& l, float& r)
{
    while (at < 0.0f)
        at += kLoopFrames;
    int i = static_cast<int>(at);
    const float f = at - static_cast<float>(i);
    i %= kLoopFrames;
    const int j = i + 1 >= kLoopFrames ? 0 : i + 1;
    const float li = recorded(b, s, i, 0), lj = recorded(b, s, j, 0);
    const float ri = recorded(b, s, i, 1), rj = recorded(b, s, j, 1);
    l = (li + f * (lj - li)) * (1.0f / 32768.0f);
    r = (ri + f * (rj - ri)) * (1.0f / 32768.0f);
}

// The loop at x (0 .. span): its last kLoopFade frames fade into those before its start (1.1.92: a
// quarter of a shorter loop).
inline void loopAt(const LoopBuffer& b, const LooprRun& s, float x, float& l, float& r)
{
    const float len = s.span;
    while (x >= len)
        x -= len;
    while (x < 0.0f)
        x += len;
    loopFrame(b, s, static_cast<float>(s.start) + x, l, r);
    const float fade = std::fmin(static_cast<float>(kLoopFade), 0.25f * len);
    const float into = x - (len - fade);
    if (into > 0.0f)
    {
        float l2, r2;
        loopFrame(b, s, static_cast<float>(s.start) + x - len, l2, r2);
        const float w = into / fade;
        l += w * (l2 - l);
        r += w * (r2 - r);
    }
}

// a head's window: rises over its first half, falls over its second; two half a grain apart add to 1
inline float grainWindow(float phase)
{
    const float u = phase < 0.5f ? 2.0f * phase : 2.0f - 2.0f * phase;
    return u * u * (3.0f - 2.0f * u);
}

// SHIFT's latency while it records: a head reads a grain behind the newest frame (into the frames
// before the start at first), so there is always something to play; once the loop is whole they read
// at its own time again
inline float shiftLatency(float speed)
{
    return kLoopGrain * std::max(1.0f, speed);
}

// latency: SHIFT's heads start that far back (0 on a whole loop: RETRIG)
inline void loopFromTop(LooprRun& s, float speed, float latency)
{
    s.ideal = 0.0f;
    s.pos = 0.0f;
    s.phase[0] = 0.0f;
    s.phase[1] = 0.5f;
    s.anchor[0] = -latency;
    s.anchor[1] = -0.5f * kLoopGrain * speed - latency;
    s.rolling = 0;
    s.ramp = 1.0f;
}

void runLoopr(State& e, float* l, float* r, uint32_t n)
{
    if (e.loop == nullptr || e.delay == nullptr)
        return;
    LoopBuffer& b = *e.loop;
    LooprRun& s = *reinterpret_cast<LooprRun*>(e.delay);
    const float* p = e.param;

    // CE-CC 1.1.80: with CH a held note plays it too (and RETRIG restarts it at each new one)
    const float channel = p[kLooprChannel];
    const uint32_t press = channel > 0.5f ? notebus::newestPress(static_cast<int>(channel)) : 0;
    const bool newNote = press != 0 && press != s.press;
    if (press != 0)
        s.press = press;
    const bool want = p[kLooprPlay] > 0.5f || press != 0;

    const float perRow = songclock::rowsPerSample() > 0.0f ? 1.0f / songclock::rowsPerSample() : kFs / 8.0f;
    const float most = static_cast<float>(kLoopFrames - kLoopFade - 2);
    const int lengthCode = static_cast<int>(p[kLooprLength]);
    const bool byNote = lengthCode >= kLooprLengthNote;
    float span;
    if (byNote)
    {
        // CE-CC 1.1.92: NOTE: a period of the note held on CH (sliding over GLIDE), the last one's once
        // let go; a 1/16 until there is one
        followNote(e, channel);
        if (e.noteHz > 0.0f)
            e.glideHz = glideTo(e.glideHz, e.noteHz, glideSeconds(p[kLooprGlide]), n);
        span = e.glideHz > 0.0f ? clampf(kFs / e.glideHz, 8.0f, most) : clampf(perRow, 256.0f, most);
    }
    else
    {
        span = static_cast<float>(static_cast<uint32_t>(clampf(kLooprRows[lengthCode] * perRow, 256.0f, most)));
    }
    const uint32_t wanted = static_cast<uint32_t>(std::ceil(span));
    if (want && !s.playing)
    {
        // a new loop from now on (the frames before it stay for the seam)
        s.start = s.write;
        s.taken = 0;
        s.length = wanted;
        s.span = span;
        loopFromTop(s, std::exp2(s.rate), shiftLatency(std::exp2(s.rate)));
        s.duck = 1.0f;
        s.jump = 0;
        s.playing = 1;
    }
    else if (!want)
    {
        s.playing = 0;
    }
    else
    {
        if (newNote && p[kLooprRetrig] > 0.5f)
            s.jump = 1;
        if (span != s.span)
        {
            // CE-CC 1.1.80: LENGTH moved while it plays: shorter keeps the start (a roll on its first
            // part); longer records on (from where it stopped) until it has it
            s.length = wanted;
            s.span = span;
            if (s.taken > wanted)
                s.taken = wanted;
            const float len = span;
            s.ideal = std::fmod(s.ideal, len);
            s.pos = std::fmod(s.pos, len);
            s.anchor[0] = std::fmod(s.anchor[0], len);
            s.anchor[1] = std::fmod(s.anchor[1], len);
        }
    }

    // the speed: PITCH and FINE, and with CH the held note's distance from MIDI note 60
    float semis = p[kLooprPitch] + p[kLooprFine] / 100.0f;
    if (channel > 0.5f && !byNote) // NOTE: the note sets the length instead
    {
        followNote(e, channel);
        if (e.noteHz > 0.0f)
            semis += 12.0f * std::log2(e.noteHz / kMidiC4Hz);
    }
    const float target = clampf(semis / 12.0f, -2.0f, 2.0f);
    const float glide = glideSeconds(p[kLooprGlide]);
    const float from = s.rate;
    s.rate = glide <= 0.0f ? target : target + (s.rate - target) * std::exp(-3.0f * n / (glide * kFs));
    const float speed0 = std::exp2(from), speed1 = std::exp2(s.rate);
    const float dSpeed = (speed1 - speed0) / n;
    const bool keep = p[kLooprMode] > 0.5f;
    const float mix = p[kLooprMix] / 127.0f;
    const float len = s.span;
    const float fadeStep = 1.0f / kLoopFade, duckStep = 1.0f / 88.0f;

    for (uint32_t i = 0; i < n; i++)
    {
        const float dryL = l[i], dryR = r != nullptr ? r[i] : dryL;
        const float wetTarget = s.playing ? 1.0f : 0.0f;
        s.wet = s.wet < wetTarget ? std::min(wetTarget, s.wet + fadeStep) : std::max(wetTarget, s.wet - fadeStep);
        // record: all the time it is off (stopped for the fade out, so the loop isn't written over while
        // it still sounds), and from PLAY until it has LENGTH
        const bool recording = s.playing ? s.taken < s.length : s.wet <= 0.0f;
        if (recording)
        {
            const float vl = clampf(dryL, -1.0f, 1.0f) * 32767.0f, vr = clampf(dryR, -1.0f, 1.0f) * 32767.0f;
            b.frame[s.write][0] = static_cast<int16_t>(vl);
            b.frame[s.write][1] = static_cast<int16_t>(vr);
            s.write = s.write + 1 >= static_cast<uint32_t>(kLoopFrames) ? 0 : s.write + 1;
            if (s.filled < static_cast<uint32_t>(kLoopFrames))
                s.filled++;
            if (s.playing)
                s.taken++;
        }
        if (s.wet <= 0.0f)
            continue;
        const float speed = speed0 + dSpeed * i;
        if (s.jump)
        {
            s.duck -= duckStep;
            if (s.duck <= 0.0f)
            {
                s.duck = 0.0f;
                s.jump = 0;
                loopFromTop(s, speed, s.taken >= s.length ? 0.0f : shiftLatency(speed));
            }
        }
        else if (s.duck < 1.0f)
        {
            s.duck = std::min(1.0f, s.duck + duckStep);
        }
        // what of the loop is there to play: all of it once recorded, else up to the newest frame
        const bool whole = s.taken >= s.length;
        const float avail = whole ? len : static_cast<float>(s.taken) - 1.0f;
        float yl = 0.0f, yr = 0.0f;
        if (!keep)
        {
            // TAPE: where the whole loop would be; ahead of the recording (played faster than it comes
            // in), the longest halving of LENGTH that is there loops, a roll in time with the whole, so
            // it is in step once the recording catches up
            float x = s.ideal, w = 1.0f;
            s.ideal += speed;
            if (s.ideal >= len)
                s.ideal -= len;
            if (x <= avail)
            {
                if (s.rolling)
                {
                    s.rolling = 0;
                    s.ramp = 0.0f;
                }
                s.ramp = std::min(1.0f, s.ramp + speed / kLoopEdge);
                w = s.ramp;
            }
            else
            {
                float chunk = len;
                while (chunk > avail && chunk > 64.0f)
                    chunk *= 0.5f;
                x = std::fmod(x, chunk);
                const float edge = kLoopEdge * speed;
                w = chunk > avail ? 0.0f : std::min(1.0f, x / edge) * std::min(1.0f, (chunk - x) / edge);
                s.rolling = 1;
            }
            s.pos = x;
            if (w > 0.0f)
            {
                loopAt(b, s, x, yl, yr);
                yl *= w;
                yr *= w;
            }
        }
        else
        {
            // SHIFT (was KEEP): the loop's clock runs with the recording. While it records, each grain
            // starts shiftLatency behind it (reading the frames before the start at first, so there is
            // no gap as it comes in); once the loop is whole each new grain starts at the loop's own
            // time, so the second time round is in step, the windows crossfading from the late ones.
            const float latency = shiftLatency(speed);
            for (int h = 0; h < 2; h++)
            {
                const float x = s.anchor[h] + s.phase[h] * kLoopGrain * speed;
                const float w = grainWindow(s.phase[h]);
                float hl = 0.0f, hr = 0.0f;
                if (s.anchor[h] >= 0.0f && (whole || x <= avail))
                    loopAt(b, s, x, hl, hr); // within the loop
                else if (x <= avail)
                    loopFrame(b, s, static_cast<float>(s.start) + x, hl, hr); // a late grain, maybe before the start
                yl += w * hl;
                yr += w * hr;
                s.phase[h] += 1.0f / kLoopGrain;
                if (s.phase[h] >= 1.0f)
                {
                    s.phase[h] -= 1.0f;
                    s.anchor[h] = whole ? s.pos : s.pos - latency;
                }
            }
            s.pos += 1.0f;
            if (s.pos >= len)
                s.pos -= len;
        }
        const float g = mix * s.wet;
        l[i] = dryL * (1.0f - g) + yl * g * s.duck;
        if (r != nullptr)
            r[i] = dryR * (1.0f - g) + yr * g * s.duck;
    }
}
} // namespace

uint16_t gatePresetMask(int pattern)
{
    return pattern >= 0 && pattern < kGatePatternCount ? kGatePatterns[pattern] : 0;
}

int gateStepLength(const int16_t* params, int step)
{
    if (step < 0 || step >= 16)
        return 0;
    if (step < 8)
        return static_cast<uint16_t>(params[kGateLens]) >> (2 * step) & 3u;
    const uint16_t bits = static_cast<uint16_t>(params[step < 12 ? kGateBitsLo : kGateBitsHi]);
    return bits >> (8 + 2 * (step % 4)) & 3u;
}

void setGateStepLength(int16_t* params, int step, int code)
{
    if (step < 0 || step >= 16)
        return;
    const int at = step < 8 ? kGateLens : step < 12 ? kGateBitsLo : kGateBitsHi;
    const int shift = step < 8 ? 2 * step : 8 + 2 * (step % 4);
    uint16_t bits = static_cast<uint16_t>(params[at]);
    bits = static_cast<uint16_t>((bits & ~(3u << shift)) | (static_cast<unsigned>(code) & 3u) << shift);
    params[at] = static_cast<int16_t>(bits);
}

uint16_t gateMask(const int16_t* params)
{
    if (params[kGatePattern] == kGateCustom)
        return static_cast<uint16_t>((params[kGateBitsLo] & 0xFF) | (params[kGateBitsHi] & 0xFF) << 8);
    return gatePresetMask(params[kGatePattern]);
}

void reset(State& e)
{
    float* delay = e.delay;
    const uint8_t reverb = e.reverb;
    CombBank* comb = e.comb; // the pool's: insertChannels takes it back
    LoopBuffer* loop = e.loop; // likewise
    std::memset(&e, 0, sizeof(e));
    e.delay = delay;
    e.reverb = reverb;
    e.comb = comb;
    e.loop = loop;
    if (comb)
        comb->ready = false;
    e.gain = 1.0f;
    cassette::init(e.tape);
    if (delay)
    {
        std::memset(delay, 0, 2 * kDelayLength * sizeof(float));
    }
}

float responseDb(const Slot& slot, float hz)
{
    if (!isEq(slot.type))
        return 0.0f;
    State e{};
    prepare(e, slot);
    const int bands = slot.type == kPq ? 6 : 3;
    uint32_t used = (1u << bands) - 1u;
    if (bands == 6)
    {
        if (e.param[12] <= 0.0f)
            used &= ~(1u << 4);
        if (e.param[13] >= 127.0f)
            used &= ~(1u << 5);
    }
    // |H(e^jw)| of the cascade: (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2)
    const float w = kTwoPi * clampf(hz, 1.0f, kFs * 0.49f) / kFs;
    const float c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2.0f * w), s2 = std::sin(2.0f * w);
    float db = slot.type == kPq ? e.param[14] : 0.0f;
    for (int b = 0; b < bands; b++)
    {
        if (!((used >> b) & 1u))
            continue;
        const Biquad& q = e.q[b];
        const float nr = q.b0 + q.b1 * c1 + q.b2 * c2, ni = -(q.b1 * s1 + q.b2 * s2);
        const float dr = 1.0f + q.a1 * c1 + q.a2 * c2, di = -(q.a1 * s1 + q.a2 * s2);
        const float mag2 = (nr * nr + ni * ni) / std::max(dr * dr + di * di, 1.0e-12f);
        db += 10.0f * std::log10(std::max(mag2, 1.0e-12f));
    }
    return db;
}

void run(State& e, const Slot& slot, float* l, float* r, uint32_t n)
{
    if (slot.type == kOff || slot.type == kReverb || isPunchEngine(slot.type) || slot.type >= kTypeCount)
        return;
    if (!e.ready || e.type != slot.type ||
        std::memcmp(e.p, slot.params, sizeof(int16_t) * describe(slot.type).count) != 0)
        prepare(e, slot);
    switch (slot.type)
    {
        case kEq3: runEq(e, 3, l, r, n, 1.0f); break;
        case kPq: runEq(e, 6, l, r, n, dbToGain(e.param[14])); break;
        case kComp:
        case kLimit:
        case kGlue:
        case kFet: runDynamics(e, slot.type, l, r, n); break;
        case kFlanger:
        case kPhaser: runFlangerPhaser(e, slot.type, l, r, n); break;
        case kChorus: runChorus(e, l, r, n); break;
        case kFilter: runFilter(e, l, r, n); break;
        case kComb: runComb(e, l, r, n); break;
        case kTwinBand: runTwinBand(e, l, r, n); break;
        case kScSend:
        {
            sidechain::send(static_cast<int>(e.param[kScSendBus]), l, r, n, e.param[kScSendLevel] / 127.0f);
            const float dry = e.param[kScSendDry];
            if (dry < 0.0f)
            {
                const float g = dry <= -60.0f ? 0.0f : dbToGain(dry);
                for (uint32_t i = 0; i < n; i++)
                    l[i] *= g;
                if (r != nullptr)
                    for (uint32_t i = 0; i < n; i++)
                        r[i] *= g;
            }
            break;
        }
        case kVocoder:
#if CE_VOCODER
            runVocoder(e, l, r, n);
#endif
            break;
        case kNoiseRect: runNoiseRect(e, l, r, n); break;
        case kRingMod: runRingMod(e, l, r, n); break;
        case kNoiseGate: runNoiseGate(e, l, r, n); break;
        case kDisperser: runDisperser(e, l, r, n); break;
        case kGate: runGate(e, l, r, n); break;
        case kLoopr: runLoopr(e, l, r, n); break;
        case kShifter:
            if (e.delay)
            {
                const float* p = e.param;
                shifter::Params sp{};
                sp.pitch = p[kShifterPitch] + p[kShifterFine] / 100.0f;
                sp.formant = p[kShifterFormant];
                sp.lock = p[kShifterLock] > 0.5f;
                sp.sloppy = p[kShifterSloppy] / 127.0f;
                sp.mix = p[kShifterMix] / 127.0f;
                sp.better = p[kShifterTrack] > 0.5f;
                // CE-CC 1.1.79: hard-tune to the held notes (PITCH then from them); 1.1.80: POLY of them
                sp.follow = p[kShifterChannel] > 0.5f;
                sp.poly = static_cast<int>(p[kShifterPoly]);
                sp.glide = glideSeconds(p[kShifterGlide]);
                sp.noteCount = sp.follow ? notebus::heldNotes(static_cast<int>(p[kShifterChannel]), sp.notesHz, sp.poly) : 0;
                shifter::process(e.delay, sp, l, r, n);
            }
            break;
        case kSmear:
            if (e.delay)
            {
                const float* p = e.param;
                const smear::Params sp{ p[kSmearQuality] / 127.0f, p[kSmearAmount] / 127.0f, p[kSmearDiffuse] / 127.0f,
                                        hzOf(p[kSmearLow]), hzOf(p[kSmearHigh]), p[kSmearMix] / 127.0f,
                                        p[kSmearHold] > 0.5f };
                smear::process(e.delay, sp, l, r, n);
            }
            break;
        case kWaveFilter: runWaveFilter(e, l, r, n); break;
        case kSpeechChip:
            if (e.delay)
            {
                const float* p = e.param;
                speechchip::Params sp;
                sp.excite = static_cast<speechchip::Excite>(p[kSpeechExcite]);
                sp.tune = p[kSpeechTune];
                sp.frameRate = lerpLog(10.0f, 200.0f, p[kSpeechRate]);
                sp.bits = static_cast<int>(p[kSpeechBits]);
                sp.order = static_cast<int>(p[kSpeechOrder]);
                sp.rate = static_cast<speechchip::Rate>(p[kSpeechSr]);
                sp.tone = lerpLog(800.0f, 16000.0f, p[kSpeechTone]);
                sp.level = dbToGain(p[kSpeechLevel]);
                sp.mix = p[kSpeechMix] / 127.0f;
                // CE-CC 1.1.74: the newest POLY held notes, each a voice sliding over GLIDE
                sp.poly = static_cast<int>(p[kSpeechPoly]);
                sp.glide = glideSeconds(p[kSpeechGlide]);
                sp.noteCount = sp.excite == speechchip::kNote
                                 ? notebus::heldNotes(static_cast<int>(p[kSpeechChannel]), sp.notesHz, sp.poly)
                                 : 0;
                speechchip::process(e.delay, sp, l, r, n);
            }
            break;
        case kCassette:
            if (e.delay)
                cassette::process(e.tape, e.delay, l, r, n);
            break;
        default: runDrive(e, slot.type, l, r, n); break;
    }
}

// CE-CC 1.1.55: an insert slot's macro unless set otherwise (in Type's order)
constexpr uint8_t kDefaultMacro[] = {
    kParams, // Off
    3,       // EQ 3: MF GAIN
    13,      // PEQ 4: HIGH CUT
    0,       // Comp: THRESH
    2,       // Limiter: GAIN
    0,       // Glue: THRESH
    0,       // FET: INPUT
    0,       // Overdrive: DRIVE
    0,       // Digiclip: DRIVE
    1,       // Bit Crush: RATE
    0,       // Tape: AMOUNT
    0,       // Tube: AMOUNT
    0,       // Brick: AMOUNT
    0,       // Console: AMOUNT
    1,       // Flanger: DEPTH
    1,       // Phaser: DEPTH
    1,       // Chorus: DEPTH
    0,       // Soft Clip: DRIVE
    0,       // Saturator: DRIVE
    0,       // Diode: DRIVE
    1,       // Exciter: AMOUNT
    4,       // Reverb: MIX
    1,       // Cassette: WOW
    5,       // Asplode: PITCH
    0,       // Tape Stop: TIME
    0,       // Grey: AMOUNT
    3,       // Filter: CUTOFF
    1,       // Comb: FREQ
    5,       // Asplode2: PITCH
    15,      // TwinBand: MIX
    1,       // SC Send: LEVEL
    3,       // Vocoder: FORMANT
    0,       // NoiseRect: AMOUNT
    1,       // Disperser: FREQ
    6,       // Gater: DEPTH
    0,       // Shifter: PITCH
    1,       // Speek: TUNE
    1,       // Smear: SMEAR
    1,       // WaveFilter: SCAN
    1,       // Ring Mod: FREQ
    0,       // Noise Gate: THRESH
    0,       // Loopr: PLAY
};
static_assert(sizeof(kDefaultMacro) == kTypeCount, "a default macro for every type");

uint8_t defaultMacro(Type type)
{
    return type < kTypeCount ? kDefaultMacro[type] : kParams;
}

} // namespace insertfx

#endif // FEATURE_REALTIME_FX
