// CE-CC: MORPH, a two-oscillator poly synth whose every sound setting is held twice, as A and B,
// and played somewhere between the two: Morph sets where, and velocity and LFO 2 (each voice its
// own) move it. Edit A/B picks the set the pages show; Copy copies one set over the other.
//
// A voice: two band-limited oscillators (triangle > saw > square > narrow pulse, continuously),
// a sub an octave below oscillator 1, noise, a drive, a state-variable filter that blends low
// pass > band pass > high pass, a filter envelope and an amp envelope (exponential, as the editor
// draws them), and two LFOs. The A/B blend is worked out once a block per voice (times and
// frequencies blend on a log scale), so morphing costs next to nothing.

#include "psyn/psyn_cpp_bridge.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

namespace polysynth
{

namespace
{

// The settings held as A and B, in this order; A's ids are 0..kSetSize-1, B's follow.
enum Morphed : int
{
    kOsc1Shape = 0,
    kOsc2Shape,
    kOsc2Pitch,
    kOsc2Detune,
    kOscMix,
    kSub,
    kNoise,
    kDrive,
    kCutoff,
    kResonance,
    kFilterType,
    kEnvAmount,
    kKeyTrack,
    kFAttack,
    kFDecay,
    kFSustain,
    kFRelease,
    kAAttack,
    kADecay,
    kASustain,
    kARelease,
    kLfo1Rate,
    kLfo1Pitch,
    kLfo1Cutoff,
    kLfo2Rate,
    kLfo2Shape,
    kLevel,
    kSetSize
};

enum class MorphParamId : int
{
    kAFirst = 0,
    kBFirst = kSetSize,
    kMorph = 2 * kSetSize,
    kEdit,
    kCopy,
    kVelMorph,
    kLfo2Morph,
    kLfo1Wave,
    kLfo2Wave,
    kLfoSync,
    kTune,
    kFine,
    kGlideMode,
    kGlideTime,
    kVolume,
};

constexpr int idA(int k) { return k; }
constexpr int idB(int k) { return kSetSize + k; }
constexpr int idOf(int set, int k) { return set ? idB(k) : idA(k); }

enum Fmt : uint8_t
{
    kFmtPercent,
    kFmtTime,
    kFmtFreq,
    kFmtSemi,
    kFmtCents,
    kFmtShape,
    kFmtType,
    kFmtBipolar,
    kFmtSemiDepth,
    kFmtOctDepth,
};

struct SetDesc
{
    const char* name;
    float defA;
    float defB;
    float min;
    float max;
    bool exponential; // edited and blended on a log scale
    Fmt fmt;
};

// A starts as a dark, slow saw pad, B as a bright, snappy square: the morph is heard at once.
constexpr std::array<SetDesc, kSetSize> kSet = { {
  { "Osc1 Shape", 1.0f, 2.3f, 0.0f, 3.0f, false, kFmtShape },
  { "Osc2 Shape", 1.0f, 2.0f, 0.0f, 3.0f, false, kFmtShape },
  { "Osc2 Pitch", 0.0f, 12.0f, -24.0f, 24.0f, false, kFmtSemi },
  { "Osc2 Detune", 7.0f, 3.0f, -50.0f, 50.0f, false, kFmtCents },
  { "Osc Mix", 0.5f, 0.35f, 0.0f, 1.0f, false, kFmtPercent },
  { "Sub", 0.3f, 0.0f, 0.0f, 1.0f, false, kFmtPercent },
  { "Noise", 0.0f, 0.05f, 0.0f, 1.0f, false, kFmtPercent },
  { "Drive", 0.1f, 0.4f, 0.0f, 1.0f, false, kFmtPercent },
  { "Cutoff", 700.0f, 2500.0f, 20.0f, 18000.0f, true, kFmtFreq },
  { "Resonance", 0.2f, 0.45f, 0.0f, 1.0f, false, kFmtPercent },
  { "Filter Type", 0.0f, 0.0f, 0.0f, 2.0f, false, kFmtType },
  { "Env Amount", 0.3f, 0.6f, -1.0f, 1.0f, false, kFmtBipolar },
  { "Key Track", 0.5f, 0.5f, 0.0f, 1.0f, false, kFmtPercent },
  { "F Attack", 0.4f, 0.002f, 0.001f, 10.0f, true, kFmtTime },
  { "F Decay", 1.5f, 0.25f, 0.001f, 10.0f, true, kFmtTime },
  { "F Sustain", 0.6f, 0.1f, 0.0f, 1.0f, false, kFmtPercent },
  { "F Release", 1.2f, 0.3f, 0.001f, 10.0f, true, kFmtTime },
  { "A Attack", 0.5f, 0.002f, 0.001f, 10.0f, true, kFmtTime },
  { "A Decay", 1.0f, 0.4f, 0.001f, 10.0f, true, kFmtTime },
  { "A Sustain", 0.9f, 0.5f, 0.0f, 1.0f, false, kFmtPercent },
  { "A Release", 1.5f, 0.35f, 0.001f, 10.0f, true, kFmtTime },
  { "LFO1 Rate", 5.0f, 5.0f, 0.05f, 50.0f, true, kFmtFreq },
  { "LFO1 > Pitch", 0.0f, 0.0f, 0.0f, 1.0f, false, kFmtSemiDepth },
  { "LFO1 > Cutoff", 0.0f, 0.0f, 0.0f, 1.0f, false, kFmtOctDepth },
  { "LFO2 Rate", 0.3f, 0.3f, 0.05f, 50.0f, true, kFmtFreq },
  { "LFO2 > Shape", 0.0f, 0.0f, 0.0f, 1.0f, false, kFmtPercent },
  { "Level", 1.0f, 1.0f, 0.0f, 1.5f, false, kFmtPercent },
} };

constexpr std::array<const char*, 6> kLfoWaveNames = { "Sine", "Triangle", "Square", "Saw", "Random", "Meander" };
constexpr int kLfoWaves = static_cast<int>(kLfoWaveNames.size());

// LFO 1's depth to pitch: up to an octave, finer at the bottom
inline float lfoPitchSemis(float d) { return 12.0f * d * d; }
// LFO 1's depth to cutoff: up to 4 octaves
inline float lfoCutoffOct(float d) { return 4.0f * d; }

// -1..1 from a 32-bit state
inline float rnd(uint32_t& s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return static_cast<int32_t>(s) * (1.0f / 2147483648.0f);
}

// An LFO, as the firmware's (core/libs/Audio/fx/lfo.h): random holds a value a cycle, meander
// glides (an S-curve) from the last random value to the next.
struct Lfo
{
    float phase = 0.0f;
    float from = 0.0f;
    float to = 0.0f;

    float value(int wave) const
    {
        const float ph = phase;
        switch (wave)
        {
            case 1: return ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph;
            case 2: return ph < 0.5f ? 1.0f : -1.0f;
            case 3: return 1.0f - 2.0f * ph;
            case 4: return to;
            case 5: return from + (to - from) * (0.5f - 0.5f * std::cos(3.1415927f * ph));
            default: return sdk::fastSine(ph);
        }
    }

    void advance(float cycles, uint32_t& seed)
    {
        phase += cycles;
        if (phase >= 1.0f)
        {
            phase -= std::floor(phase);
            from = to;
            to = rnd(seed);
        }
    }

    void restart(uint32_t& seed)
    {
        phase = 0.0f;
        from = 0.0f;
        to = rnd(seed);
    }
};

// Exponential ADSR, the shape the editor draws (strSynthVisual::envRise / envFall): the attack
// aims at 1.02 and reaches 1 at its time, decay and release close as exp(-5 t / T).
struct Env
{
    enum Stage : uint8_t
    {
        kIdle,
        kAttack,
        kDecay,
        kSustain,
        kRelease,
    };
    Stage stage = kIdle;
    float level = 0.0f;
    float relFrom = 0.0f;
    float cA = 1.0f, cD = 1.0f, cR = 1.0f;
    float sustain = 1.0f;

    static float coeff(float sec, float k)
    {
        return 1.0f - std::exp(-k / (std::max(sec, 0.0005f) * sdk::kSampleRate));
    }
    void set(float a, float d, float s, float r)
    {
        cA = coeff(a, 3.9318256f);
        cD = coeff(d, 5.0f);
        cR = coeff(r, 5.0f);
        sustain = s;
    }
    void gate(bool on)
    {
        if (on)
        {
            stage = kAttack;
        }
        else if (stage != kIdle)
        {
            stage = kRelease;
            relFrom = level;
        }
    }
    float tick()
    {
        switch (stage)
        {
            case kAttack:
                level += cA * (1.02f - level);
                if (level >= 1.0f)
                {
                    level = 1.0f;
                    stage = kDecay;
                }
                break;
            case kDecay:
                level += cD * (sustain - level);
                if (std::abs(level - sustain) < 1e-4f)
                {
                    stage = kSustain;
                }
                break;
            case kSustain: level = sustain; break;
            case kRelease:
                level += cR * (0.0f - level);
                if (level < 1e-4f)
                {
                    level = 0.0f;
                    stage = kIdle;
                }
                break;
            default: break;
        }
        return level;
    }

    // for the editor: the stage as psyn's PSYN_ENV_*, and how far through it by time
    uint8_t liveStage() const
    {
        static constexpr uint8_t kMap[5] = { 0, 1, 3, 4, 5 };
        return kMap[stage];
    }
    float livePhase() const
    {
        auto byTime = [](float left)
        { return left >= 1.0f ? 0.0f : left <= 0.0f ? 1.0f : std::min(1.0f, -std::log(left) * 0.2f); };
        switch (stage)
        {
            case kAttack: return std::min(1.0f, -std::log(std::max(1e-6f, 1.0f - level / 1.02f)) / 3.9318256f);
            case kDecay: return sustain < 0.999f ? byTime((level - sustain) / (1.0f - sustain)) : 1.0f;
            case kSustain: return 0.5f;
            case kRelease: return relFrom > 0.0001f ? byTime(level / relFrom) : 1.0f;
            default: return 0.0f;
        }
    }
};

// polyBLEP: the band-limited step's correction near a discontinuity at phase 0
inline float blep(float t, float dt)
{
    if (t < dt)
    {
        const float x = t / dt;
        return x + x - x * x - 1.0f;
    }
    if (t > 1.0f - dt)
    {
        const float x = (t - 1.0f) / dt;
        return x * x + x + x + 1.0f;
    }
    return 0.0f;
}

// one sample of a shape (0 triangle, 1 saw, 2 square, 3 a 10 % pulse; in between they blend,
// and from square to pulse the width narrows)
inline float oscSample(float ph, float dt, float shape)
{
    if (shape < 1.0f)
    {
        const float tri = 1.0f - 4.0f * std::abs(ph - 0.5f);
        const float saw = 2.0f * ph - 1.0f - blep(ph, dt);
        return tri + (saw - tri) * shape;
    }
    if (shape < 2.0f)
    {
        const float saw = 2.0f * ph - 1.0f - blep(ph, dt);
        float ph2 = ph + 0.5f;
        ph2 -= ph2 >= 1.0f ? 1.0f : 0.0f;
        const float sq = (ph < 0.5f ? 1.0f : -1.0f) + blep(ph, dt) - blep(ph2, dt);
        const float t = shape - 1.0f;
        return saw + (sq - saw) * t;
    }
    const float pw = 0.5f - 0.4f * std::min(1.0f, shape - 2.0f);
    float ph2 = ph + 1.0f - pw;
    ph2 -= ph2 >= 1.0f ? 1.0f : 0.0f;
    const float dc = 2.0f * pw - 1.0f; // a narrow pulse sits off zero
    return (ph < pw ? 1.0f : -1.0f) + blep(ph, dt) - blep(ph2, dt) - dc;
}

// a tanh-like soft clip
inline float softClip(float x)
{
    x = std::clamp(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

// the filter's response at f (Hz), for the drawings: the TPT state-variable filter's low, band
// and high passes blended by type, at cutoff fc and damping k
inline float filterMag(float f, float fc, float k, float type)
{
    const float w = f / std::max(fc, 1.0f);
    const float re = 1.0f - w * w;
    const float im = k * w;
    const float den = std::sqrt(re * re + im * im);
    const float lp = 1.0f / den;
    const float bp = k * w / den;
    const float hp = w * w / den;
    if (type < 1.0f)
    {
        return lp + (bp - lp) * type;
    }
    const float t = type - 1.0f;
    return bp + (hp - bp) * t;
}

inline float resToK(float res) { return 2.0f - 1.96f * std::clamp(res, 0.0f, 1.0f); }

// the editor shows one set at a time (Edit A/B); the pages' bindings follow it
int s_editSet = 0;

class MorphVoice;

template<int Id>
struct SetParam
{
    void operator()(MorphVoice& v, Patch::optional_paramvalue_t val) const;
};

class MorphVoice : public sdk::CustomSynthVoice<MorphVoice, MorphParamId>
{
  public:
    explicit MorphVoice(int idx)
      : voiceIdx(idx)
    {
        for (int k = 0; k < kSetSize; ++k)
        {
            a[k] = kSet[k].defA;
            b[k] = kSet[k].defB;
        }
        seed = 0x9E3779B9u * static_cast<uint32_t>(idx + 1);
        blend();
    }

    bool isActive() final { return amp.stage != Env::kIdle; }

    void tickIdle(const InstrumentVoiceContext& /*ctx*/) final {}

    void setMorphed(int id, float val)
    {
        if (id < kSetSize)
        {
            a[id] = val;
        }
        else
        {
            b[id - kSetSize] = val;
        }
    }

    void onNoteOn(const InstrumentVoiceContext& /*ctx*/, note_t note, float velocity, bool isLegatoStep) final
    {
        const float target = static_cast<float>(note);
        if (!hasPlayedAnyNote || glideTimeSec <= 0.001f || (playMode == PlayMode::kLegato && !isLegatoStep))
        {
            currentNote = target;
        }
        targetNote = target;
        hasPlayedAnyNote = true;
        velocity_ = velocity;
        if (isLegatoStep)
        {
            return;
        }
        if (amp.stage == Env::kIdle)
        {
            ph1 = ph2 = 0.0f;
            subSign = 1.0f;
            s1 = s2 = 0.0f;
        }
        if (lfoSync == 1)
        {
            lfo1.restart(seed);
            lfo2.restart(seed);
        }
        blend();
        amp.gate(true);
        fenv.gate(true);
    }

    void onNoteOff(const InstrumentVoiceContext& /*ctx*/, note_t /*note*/) final
    {
        amp.gate(false);
        fenv.gate(false);
    }

    void renderVoiceAudio(const InstrumentVoiceContext& /*ctx*/, AudioBufferStereoRef outputBuffer)
    {
        auto outL = outputBuffer[0];
        auto outR = outputBuffer[1];
        if (amp.stage == Env::kIdle)
        {
            std::fill(outL.begin(), outL.end(), 0.0f);
            std::fill(outR.begin(), outR.end(), 0.0f);
            return;
        }
        const int n = static_cast<int>(outL.size());
        const float blockSec = static_cast<float>(n) / sdk::kSampleRate;

        // once a block: glide, the LFOs, the blend, and what follows from it
        if (std::abs(currentNote - targetNote) > 0.001f)
        {
            const float step = glideTimeSec > 0.001f ? 24.0f * blockSec / glideTimeSec : 1000.0f;
            currentNote += std::clamp(targetNote - currentNote, -step, step);
        }
        lfo1.advance(cur[kLfo1Rate] * blockSec, seed);
        lfo2.advance(cur[kLfo2Rate] * blockSec, seed);
        lfo1Now = lfo1.value(lfo1Wave);
        lfo2Now = lfo2.value(lfo2Wave);
        blend();

        const float note = currentNote + tuneSemi + fineCents * 0.01f + pitchBendSemitones +
                           lfo1Now * lfoPitchSemis(cur[kLfo1Pitch]);
        const float f1 = 440.0f * sdk::fastPow2((note - 69.0f) * (1.0f / 12.0f));
        const float f2 = f1 * sdk::fastPow2((cur[kOsc2Pitch] + cur[kOsc2Detune] * 0.01f) * (1.0f / 12.0f));
        const float dt1 = std::min(f1 / sdk::kSampleRate, 0.45f);
        const float dt2 = std::min(f2 / sdk::kSampleRate, 0.45f);
        const float shapeMod = lfo2Now * cur[kLfo2Shape] * 1.5f;
        const float sh1 = std::clamp(cur[kOsc1Shape] + shapeMod, 0.0f, 3.0f);
        const float sh2 = std::clamp(cur[kOsc2Shape] + shapeMod, 0.0f, 3.0f);
        const float g1 = (1.0f - cur[kOscMix]) * 1.4f;
        const float g2 = cur[kOscMix] * 1.4f;
        const float gSub = cur[kSub] * 0.8f;
        const float gNoise = cur[kNoise] * 0.7f;
        const float driveGain = 1.0f + cur[kDrive] * 6.0f;
        const float driveNorm = 1.0f / (1.0f + cur[kDrive] * 1.5f);
        const float k = resToK(cur[kResonance]);
        const float type = cur[kFilterType];
        const float lpW = type < 1.0f ? 1.0f - type : 0.0f;
        const float bpW = type < 1.0f ? type : 2.0f - type;
        const float hpW = type > 1.0f ? type - 1.0f : 0.0f;
        amp.set(cur[kAAttack], cur[kADecay], cur[kASustain], cur[kARelease]);
        fenv.set(cur[kFAttack], cur[kFDecay], cur[kFSustain], cur[kFRelease]);

        // the cutoff: its base, key tracking (around C4) and LFO 1 in octaves; the envelope adds
        // up to 6 octaves each sample, worked into g at the start and end of the block
        const float baseOct = std::log2(cur[kCutoff]) + (note - 60.0f) / 12.0f * cur[kKeyTrack] +
                              lfo1Now * lfoCutoffOct(cur[kLfo1Cutoff]);
        const float envOct = cur[kEnvAmount] * 6.0f;
        auto gOf = [&](float envLevel)
        {
            const float fc = std::clamp(std::exp2(baseOct + envOct * envLevel), 16.0f, 18000.0f);
            return std::tan(3.1415927f * fc / sdk::kSampleRate);
        };
        const float gStart = gOf(fenv.level);
        // look ahead: the envelope at the block's end, without moving it
        Env ahead = fenv;
        for (int i = 0; i < n; ++i)
        {
            ahead.tick();
        }
        const float gEnd = gOf(ahead.level);
        liveCutoff = std::clamp(std::exp2(baseOct + envOct * ahead.level), 16.0f, 18000.0f);
        const float gStep = (gEnd - gStart) / static_cast<float>(n);
        float g = gStart;
        const float level = cur[kLevel] * volume * 0.5f;
        float peak = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            // oscillators
            float x = oscSample(ph1, dt1, sh1) * g1 + oscSample(ph2, dt2, sh2) * g2;
            // the sub flips at each of oscillator 1's wraps (band-limited)
            float sub = subSign;
            if (ph1 < dt1)
            {
                sub += subSign * blep(ph1, dt1);
            }
            else if (ph1 > 1.0f - dt1)
            {
                sub -= subSign * blep(ph1, dt1);
            }
            x += sub * gSub + rnd(noiseState) * gNoise;
            ph1 += dt1;
            if (ph1 >= 1.0f)
            {
                ph1 -= 1.0f;
                subSign = -subSign;
            }
            ph2 += dt2;
            ph2 -= ph2 >= 1.0f ? 1.0f : 0.0f;

            x = softClip(x * driveGain * 0.5f) * driveNorm * 2.0f;

            // filter (TPT state variable)
            fenv.tick();
            const float hp = (x - (g + k) * s1 - s2) / (1.0f + g * (g + k));
            const float bp = g * hp + s1;
            s1 = g * hp + bp;
            const float lp = g * bp + s2;
            s2 = g * bp + lp;
            g += gStep;
            const float y = lp * lpW + bp * bpW * k + hp * hpW;

            const float out = y * amp.tick() * level;
            outL[i] = out;
            outR[i] = out;
            peak = std::max(peak, std::abs(out));
        }
        if (!std::isfinite(s1) || !std::isfinite(s2))
        {
            s1 = s2 = 0.0f;
        }
        (void)peak;
    }

    void renderVoiceAudio(const InstrumentVoiceContext& ctx,
                          [[maybe_unused]] std::optional<AudioBufferStereoRef> inputBuffer,
                          AudioBufferStereoRef outputBuffer,
                          std::span<AudioBufferRef> /*auxOutBuffer*/)
    {
        renderVoiceAudio(ctx, outputBuffer);
    }

    // one cycle of the two oscillators as mixed now
    void renderGraph(std::span<float> points) override
    {
        const float ratio = sdk::fastPow2((cur[kOsc2Pitch] + cur[kOsc2Detune] * 0.01f) * (1.0f / 12.0f));
        const float g1 = 1.0f - cur[kOscMix];
        const float g2 = cur[kOscMix];
        const float dt = 1.0f / static_cast<float>(points.size());
        for (size_t i = 0; i < points.size(); ++i)
        {
            const float p = static_cast<float>(i) * dt;
            float p2 = p * ratio;
            p2 -= std::floor(p2);
            points[i] = std::clamp((oscSample(p, dt, cur[kOsc1Shape]) * g1 + oscSample(p2, dt * ratio, cur[kOsc2Shape]) * g2) *
                                     0.9f,
                                   -1.0f, 1.0f);
        }
    }

    // CE-CC: what the voice does now, for the editor: the envelopes, the cutoff, the LFOs, where
    // it is between A and B, and every setting of the set shown as the blend has it now
    int getLiveValues(std::span<LiveValue> out) override
    {
        int n = 0;
        auto put = [&](int id, uint8_t kind, uint8_t stage, float value, float phase)
        {
            if (n < static_cast<int>(out.size()))
            {
                out[n++] = LiveValue{ .paramId = static_cast<int16_t>(id), .kind = kind, .stage = stage, .value = value,
                                      .phase = phase };
            }
        };
        const int set = s_editSet;
        const bool on = amp.stage != Env::kIdle;
        put(idOf(set, kAAttack), 1, amp.liveStage(), amp.level, amp.livePhase());
        put(idOf(set, kFAttack), 1, fenv.liveStage(), fenv.level, fenv.livePhase());
        put(idOf(set, kCutoff), 0, 0, on ? liveCutoff : cur[kCutoff], 0.0f);
        put(idOf(set, kLfo1Rate), 2, 0, lfo1Now, lfo1.phase);
        put(idOf(set, kLfo2Rate), 2, 0, lfo2Now, lfo2.phase);
        put(*MorphParamId::kMorph, 0, 0, morphNow, 0.0f);
        for (int k = 0; k < kSetSize; ++k)
        {
            const bool envTime = k == kFAttack || k == kFDecay || k == kFRelease || k == kAAttack || k == kADecay ||
                                 k == kARelease;
            if (envTime || k == kCutoff || k == kLfo1Rate || k == kLfo2Rate)
            {
                continue;
            }
            put(idOf(set, k), 0, 0, cur[k], 0.0f);
        }
        return n;
    }

    // CE-CC: the editor's pages, flat sections: Edit (a switch), Morph, Osc, Mix, Filter, Env
    // (screen 2, key 5 + 256: the amp envelope), LFO, Global
    static bool editorPage(int section, EditorPage& page)
    {
        auto title = [&](const char* t) { std::strncpy(page.title, t, sizeof(page.title) - 1); };
        const int set = s_editSet;
        switch (section)
        {
            case 1: page.widget = 5; title("A > B"); return true;
            case 2: page.widget = 5; title(set ? "Waves B" : "Waves A"); return true;
            case 4: page.widget = 5; title(set ? "Filter B" : "Filter A"); return true;
            case 5:
            case 5 + 256:
            {
                const bool isAmp = section == 5 + 256;
                page.widget = 1;
                page.bind[0] = idOf(set, isAmp ? kAAttack : kFAttack);
                page.bind[2] = idOf(set, isAmp ? kADecay : kFDecay);
                page.bind[3] = idOf(set, isAmp ? kASustain : kFSustain);
                page.bind[4] = idOf(set, isAmp ? kARelease : kFRelease);
                title(isAmp ? "Amp" : "Filter env");
                return true;
            }
            case 6:
                page.widget = 3;
                page.bind[0] = idOf(set, kLfo1Rate);
                page.bind[1] = idOf(set, kLfo1Cutoff);
                page.bind[2] = *MorphParamId::kLfo1Wave;
                title("LFO 1");
                return true;
            default: return false;
        }
    }

    int drawEditor(int section, int selectedParam, int w, int h, std::span<DrawCmd> out) override
    {
        int n = 0;
        auto put = [&](uint8_t op, uint8_t color, uint8_t width, int x0, int y0, int x1 = 0, int y1 = 0)
        {
            if (n < static_cast<int>(out.size()))
            {
                out[n++] = DrawCmd{ .op = op, .color = color, .width = width, .reserved = 0,
                                    .x0 = static_cast<int16_t>(x0), .y0 = static_cast<int16_t>(y0),
                                    .x1 = static_cast<int16_t>(x1), .y1 = static_cast<int16_t>(y1) };
            }
        };
        constexpr uint8_t kLine = 1, kRect = 2, kFrame = 3, kPoint = 4, kStrip = 5, kTo = 6;
        constexpr uint8_t kDrawing = 0, kGrid = 1, kSelected = 2, kMod = 3, kDim = 4, kMacro = 7;
        const int set = s_editSet;
        const bool on = amp.stage != Env::kIdle;

        // a wave: one cycle (two if osc 2 runs an octave up or more), in a box
        auto wave = [&](int top, int bottom, float sh1, float sh2, float mix, float ratio, uint8_t color)
        {
            const int left = 12, right = w - 12, mid = (top + bottom) / 2, amp2 = (bottom - top) / 2 - 4;
            put(kLine, kGrid, 16, left, mid, right, mid);
            constexpr int kPoints = 64;
            for (int i = 0; i < kPoints; ++i)
            {
                const float p = static_cast<float>(i) / (kPoints - 1);
                float p2 = p * ratio;
                p2 -= std::floor(p2);
                // drawn without the band-limiting (dt tiny): the shape, not its edges
                const float v = oscSample(p, 1e-4f, sh1) * (1.0f - mix) + oscSample(p2, 1e-4f, sh2) * mix;
                put(i == 0 ? kStrip : kTo, color, 32, left + static_cast<int>(p * (right - left)),
                    mid - static_cast<int>(std::clamp(v, -1.2f, 1.2f) * amp2 * 0.8f));
            }
        };
        // the filter's response, 20 Hz to 20 kHz on a log scale
        auto response = [&](int top, int bottom, float fc, float res, float type, uint8_t color)
        {
            const int left = 12, right = w - 12;
            const float lo = std::log2(20.0f), hi = std::log2(20000.0f);
            for (float f : { 100.0f, 1000.0f, 10000.0f })
            {
                const int x = left + static_cast<int>((std::log2(f) - lo) / (hi - lo) * (right - left));
                put(kLine, kGrid, 16, x, top, x, bottom);
            }
            const float k = resToK(res);
            constexpr int kPoints = 64;
            for (int i = 0; i < kPoints; ++i)
            {
                const float u = static_cast<float>(i) / (kPoints - 1);
                const float f = std::exp2(lo + u * (hi - lo));
                const float db = 20.0f * std::log10(std::max(1e-4f, filterMag(f, fc, k, type)));
                const float y = std::clamp((db + 36.0f) / 54.0f, 0.0f, 1.0f); // -36..+18 dB
                put(i == 0 ? kStrip : kTo, color, 32, left + static_cast<int>(u * (right - left)),
                    bottom - static_cast<int>(y * (bottom - top)));
            }
        };
        const auto ratioOf = [](float pitch, float detune)
        { return std::clamp(sdk::fastPow2((pitch + detune * 0.01f) * (1.0f / 12.0f)), 0.25f, 4.0f); };

        if (section == 1)
        {
            // A to B: where Morph is set, and where this voice is now (velocity and LFO 2)
            const int left = 24, right = w - 24, y = 30;
            put(kLine, kGrid, 48, left, y, right, y);
            put(kRect, kDim, 0, left - 10, y - 10, left, y + 10);   // A
            put(kFrame, kDim, 16, right, y - 10, right + 10, y + 10); // B
            const int xm = left + static_cast<int>(std::clamp(morph, 0.0f, 1.0f) * (right - left));
            put(kLine, selectedParam == *MorphParamId::kMorph ? kSelected : kMacro, 48, xm, y - 12, xm, y + 12);
            if (on)
            {
                put(kPoint, kMod, 0, left + static_cast<int>(morphNow * (right - left)), y, 7);
            }
            // the sound as blended now: the wave, then the filter
            const int midY = h / 2 + 10;
            wave(56, midY - 8, cur[kOsc1Shape], cur[kOsc2Shape], cur[kOscMix], ratioOf(cur[kOsc2Pitch], cur[kOsc2Detune]),
                 kDrawing);
            response(midY + 8, h - 8, on ? liveCutoff : cur[kCutoff], cur[kResonance], cur[kFilterType], kDrawing);
            return n;
        }
        if (section == 2)
        {
            // the set shown: oscillator 1 above, 2 below, and the two as mixed in this set
            const float* s = set ? b.data() : a.data();
            const float r = ratioOf(s[kOsc2Pitch], s[kOsc2Detune]);
            const int third = h / 3;
            auto sel = [&](int k, uint8_t otherwise) { return selectedParam == idOf(set, k) ? kSelected : otherwise; };
            wave(8, third - 4, s[kOsc1Shape], 0.0f, 0.0f, 1.0f, sel(kOsc1Shape, kDrawing));
            wave(third + 4, 2 * third - 4, 0.0f, s[kOsc2Shape], 1.0f, r,
                 sel(kOsc2Shape, sel(kOsc2Pitch, sel(kOsc2Detune, kDrawing))));
            wave(2 * third + 4, h - 8, s[kOsc1Shape], s[kOsc2Shape], s[kOscMix], r, kDim);
            return n;
        }
        if (section == 4)
        {
            // the set shown, and the blend now
            const float* s = set ? b.data() : a.data();
            response(8, h - 8, on ? liveCutoff : cur[kCutoff], cur[kResonance], cur[kFilterType], kMod);
            response(8, h - 8, s[kCutoff], s[kResonance], s[kFilterType],
                     selectedParam == idOf(set, kCutoff) || selectedParam == idOf(set, kResonance) ||
                         selectedParam == idOf(set, kFilterType)
                       ? kSelected
                       : kDrawing);
            return n;
        }
        return -1;
    }

    static const char* paramHelp(int id)
    {
        if (id >= 0 && id < 2 * kSetSize)
        {
            switch (id % kSetSize)
            {
                case kOsc1Shape: return "Triangle > saw > square > narrow pulse, smoothly between";
                case kOsc2Shape: return "Oscillator 2's shape, as oscillator 1's";
                case kOsc2Pitch: return "Oscillator 2 against 1, in semitones (blends smoothly)";
                case kOsc2Detune: return "Oscillator 2's fine tuning against 1, in cents";
                case kOscMix: return "Oscillator 1 to oscillator 2";
                case kSub: return "A square an octave below oscillator 1";
                case kNoise: return "White noise into the filter";
                case kDrive: return "Saturation before the filter";
                case kCutoff: return "The filter's cutoff; the green mark is where it is now";
                case kResonance: return "The filter's peak at the cutoff; it whistles near the top";
                case kFilterType: return "Low pass > band pass > high pass, smoothly between";
                case kEnvAmount: return "How far the filter envelope moves the cutoff, up or down";
                case kKeyTrack: return "How much the cutoff follows the note";
                case kFAttack:
                case kFDecay:
                case kFSustain:
                case kFRelease: return "The filter envelope";
                case kAAttack:
                case kADecay:
                case kASustain:
                case kARelease: return "The amp envelope";
                case kLfo1Rate: return "LFO 1's speed (each voice its own)";
                case kLfo1Pitch: return "LFO 1 to pitch: vibrato, up to an octave";
                case kLfo1Cutoff: return "LFO 1 to the cutoff, up to 4 octaves";
                case kLfo2Rate: return "LFO 2's speed (each voice its own)";
                case kLfo2Shape: return "LFO 2 to both oscillators' shapes";
                case kLevel: return "This set's level, to balance A against B";
                default: return nullptr;
            }
        }
        switch (static_cast<MorphParamId>(id))
        {
            case MorphParamId::kMorph: return "Where the sound is between A and B";
            case MorphParamId::kEdit: return "Which set the pages show and edit: A or B";
            case MorphParamId::kCopy: return "Copies one set over the other (then reads -)"; // not on a page since 1.1.118
            case MorphParamId::kVelMorph: return "How far a hard note moves towards B (or A)";
            case MorphParamId::kLfo2Morph: return "LFO 2 moves each voice between A and B";
            case MorphParamId::kLfo1Wave: return "LFO 1's wave";
            case MorphParamId::kLfo2Wave: return "LFO 2's wave";
            case MorphParamId::kLfoSync: return "Free: the LFOs run on; Note: they restart with each note";
            case MorphParamId::kTune: return "Pitch in semitones";
            case MorphParamId::kFine: return "Pitch in cents";
            case MorphParamId::kGlideMode: return "When it glides: always, on overlapping notes, or legato";
            case MorphParamId::kGlideTime: return "How long it takes to slide to a new note";
            case MorphParamId::kVolume: return "Output level";
            default: return nullptr;
        }
    }

    static void randomizePatch(Patch& patch, uint32_t seedIn)
    {
        psyn::Rng rng(seedIn);
        for (int set = 0; set < 2; ++set)
        {
            auto put = [&](int k, float v) { patch.setParamValue(idOf(set, k), v, Patch::ParamChangeSource::kPatchAssign); };
            put(kOsc1Shape, rng.range(0.0f, 3.0f));
            put(kOsc2Shape, rng.range(0.0f, 3.0f));
            put(kOsc2Pitch, rng.chance(0.6f) ? 0.0f : static_cast<float>(rng.chance(0.5f) ? 12 : rng.rangeInt(-12, 19)));
            put(kOsc2Detune, rng.range(-15.0f, 15.0f));
            put(kOscMix, rng.range(0.2f, 0.8f));
            put(kSub, rng.chance(0.5f) ? rng.range(0.0f, 0.6f) : 0.0f);
            put(kNoise, rng.chance(0.25f) ? rng.range(0.0f, 0.3f) : 0.0f);
            put(kDrive, rng.range(0.0f, 0.6f));
            put(kCutoff, rng.expRange(150.0f, 8000.0f));
            put(kResonance, rng.range(0.0f, 0.7f));
            put(kFilterType, rng.chance(0.7f) ? 0.0f : rng.range(0.0f, 2.0f));
            put(kEnvAmount, rng.range(-0.3f, 0.8f));
            put(kFAttack, rng.expRange(0.001f, 2.0f));
            put(kFDecay, rng.expRange(0.05f, 3.0f));
            put(kFSustain, rng.range(0.0f, 0.8f));
            put(kFRelease, rng.expRange(0.05f, 3.0f));
            put(kAAttack, rng.expRange(0.001f, 1.5f));
            put(kADecay, rng.expRange(0.05f, 3.0f));
            put(kASustain, rng.range(0.3f, 1.0f));
            put(kARelease, rng.expRange(0.05f, 3.0f));
            put(kLfo1Pitch, rng.chance(0.2f) ? rng.range(0.0f, 0.15f) : 0.0f);
            put(kLfo1Cutoff, rng.chance(0.3f) ? rng.range(0.0f, 0.4f) : 0.0f);
            put(kLfo2Shape, rng.chance(0.3f) ? rng.range(0.0f, 0.5f) : 0.0f);
            // near full, so neither set comes out silent (or stays so: the editor's Page Rnd
            // leaves levels alone)
            put(kLevel, rng.range(0.85f, 1.1f));
        }
        patch.setParamValue(*MorphParamId::kLfo2Morph, rng.chance(0.4f) ? rng.range(-0.6f, 0.6f) : 0.0f,
                            Patch::ParamChangeSource::kPatchAssign);
    }

    static void createMetadata(const Patch& patch, Patch::Metadata& metadata)
    {
        using namespace polysynth::sdk;

        metadata.params.resize(enumutil::EnumMax<MorphParamId>::value + 1);
        metadata.params.shrink_to_fit();
        if (paramHandlers.empty())
        {
            paramHandlers.resize(enumutil::EnumMax<MorphParamId>::value + 1);
        }
        ParamHelper<MorphVoice> helper(metadata, paramHandlers);

        const int set = std::clamp<int>(std::lround(patch.getParamValue(*MorphParamId::kEdit).value_or(0.0f)), 0, 1);
        s_editSet = set;

        addSet(helper, std::make_integer_sequence<int, 2 * kSetSize>{});

        helper.addParam(*MorphParamId::kMorph,
                        { .displayName = "Morph",
                          .defaultValue = 0.0f,
                          .minValue = 0,
                          .maxValue = 1,
                          .midiCC = *MidiCCs::kOscParam0,
                          .valueFormatter =
                            [](const Patch&, Patch::paramvalue_t v)
                          { return fmt::format("A {:d} : {:d} B", 100 - static_cast<int>(std::lround(v * 100.0f)),
                                               static_cast<int>(std::lround(v * 100.0f))); } },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.morph = *val; });

        helper.addParam(*MorphParamId::kEdit,
                        { .displayName = "Edit",
                          .defaultValue = 0,
                          .minValue = 0,
                          .maxValue = 1,
                          .isEnum = true,
                          .invalidatesOtherMetadata = true,
                          .valueFormatter = [](const Patch&, Patch::paramvalue_t v)
                          { return std::string(std::lround(v) ? "B" : "A"); } },
                        [](auto&, Patch::optional_paramvalue_t) {});

        helper.addParam(*MorphParamId::kCopy,
                        { .displayName = "Copy",
                          .defaultValue = 0,
                          .minValue = 0,
                          .maxValue = 2,
                          .isEnum = true,
                          .valueFormatter =
                            [](const Patch&, Patch::paramvalue_t v)
                          {
                              constexpr std::array kNames = { "-", "A > B", "B > A" };
                              return std::string(kNames[std::clamp<int>(std::lround(v), 0, 2)]);
                          } },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.copySets(std::lround(*val)); });

        helper.addParam(*MorphParamId::kVelMorph,
                        { .displayName = "Vel > Morph",
                          .defaultValue = 0.0f,
                          .minValue = -1,
                          .maxValue = 1,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.velMorph = *val; });

        helper.addParam(*MorphParamId::kLfo2Morph,
                        { .displayName = "LFO2 > Morph",
                          .defaultValue = 0.0f,
                          .minValue = -1,
                          .maxValue = 1,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.lfo2Morph = *val; });

        const auto waveFormatter = [](const Patch&, Patch::paramvalue_t v)
        { return std::string(kLfoWaveNames[std::clamp<int>(std::lround(v), 0, kLfoWaves - 1)]); };
        helper.addParam(*MorphParamId::kLfo1Wave,
                        { .displayName = "LFO1 Wave",
                          .defaultValue = 0,
                          .minValue = 0,
                          .maxValue = kLfoWaves - 1,
                          .isEnum = true,
                          .valueFormatter = waveFormatter },
                        [](auto& v, Patch::optional_paramvalue_t val)
                        { v.lfo1Wave = std::clamp<int>(std::lround(*val), 0, kLfoWaves - 1); });
        helper.addParam(*MorphParamId::kLfo2Wave,
                        { .displayName = "LFO2 Wave",
                          .defaultValue = 1,
                          .minValue = 0,
                          .maxValue = kLfoWaves - 1,
                          .isEnum = true,
                          .valueFormatter = waveFormatter },
                        [](auto& v, Patch::optional_paramvalue_t val)
                        { v.lfo2Wave = std::clamp<int>(std::lround(*val), 0, kLfoWaves - 1); });

        helper.addParam(*MorphParamId::kLfoSync,
                        { .displayName = "LFO Sync",
                          .defaultValue = 0,
                          .minValue = 0,
                          .maxValue = 1,
                          .isEnum = true,
                          .valueFormatter = [](const Patch&, Patch::paramvalue_t v)
                          { return std::string(std::lround(v) ? "Note" : "Free"); } },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.lfoSync = static_cast<int>(std::lround(*val)); });

        helper.addParam(*MorphParamId::kTune,
                        { .displayName = "Tune",
                          .defaultValue = 0.0f,
                          .minValue = -24,
                          .maxValue = 24,
                          .valueFormatter = createSemitoneFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.tuneSemi = std::round(*val); });

        helper.addParam(*MorphParamId::kFine,
                        { .displayName = "Fine",
                          .defaultValue = 0.0f,
                          .minValue = -100,
                          .maxValue = 100,
                          .valueFormatter = createCentsFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.fineCents = *val; });

        helper.addParam(
          *MorphParamId::kGlideMode,
          { .displayName = "Glide Mode",
            .defaultValue = 0,
            .minValue = 0,
            .maxValue = 2,
            .isEnum = true,
            .valueFormatter =
              [](const Patch&, Patch::paramvalue_t value)
            {
                constexpr std::array kModes = { "Always", "Overlap", "Legato" };
                return std::string(kModes.at(std::clamp<int>(std::lround(value), 0, 2)));
            } },
          [](auto& v, Patch::optional_paramvalue_t val)
          { v.playMode = static_cast<PlayMode>(std::clamp<int>(std::lround(*val), 0, 2)); });

        helper.addParam(*MorphParamId::kGlideTime,
                        { .displayName = "Glide Time",
                          .defaultValue = 0.0f,
                          .minValue = 0.0f,
                          .maxValue = 2.0f,
                          .editCurve = Param::Curve::kExponential,
                          .valueFormatter = createTimeFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.glideTimeSec = *val; });

        helper.addParam(*MorphParamId::kVolume,
                        { .displayName = "Volume",
                          .defaultValue = 1.0f,
                          .minValue = 0.0f,
                          .maxValue = 2.0f,
                          .macroOperation = Param::MacroOperation::kMult,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.volume = *val; });

        // the pages: the set chosen by Edit
        auto P = [](int id) { return EditorElement{ .type = EditorElement::Type::kParam, .id = id }; };
        auto X = [&](int k) { return P(idOf(set, k)); };
        auto G = [&](MorphParamId id) { return P(*id); };
        const char* const ab = set ? " B" : " A";
        const std::string osc = std::string("Osc") + ab, mix = std::string("Mix") + ab, flt = std::string("Filter") + ab,
                          lfo = std::string("LFO") + ab;

        // Edit alone on the first page: CE-CC's editor makes it the leftmost button, a switch
        // (Copy and Shift + Copy there copy and paste a set)
        const std::string envName = std::string("Env") + ab;
        metadata.layoutFlat = Patch::Metadata::EditorLayout{
            .sections = {
              { .name = "Edit", .shortName = "Edit", .elements = { G(MorphParamId::kEdit) } },
              { .name = "Morph",
                .shortName = "Morph",
                .elements = { G(MorphParamId::kMorph), G(MorphParamId::kVelMorph), G(MorphParamId::kLfo2Morph) } },
              { .name = osc, .shortName = osc, .elements = { X(kOsc1Shape), X(kOsc2Shape), X(kOsc2Pitch), X(kOsc2Detune) } },
              { .name = mix, .shortName = mix, .elements = { X(kOscMix), X(kSub), X(kNoise), X(kDrive), X(kLevel) } },
              { .name = flt,
                .shortName = flt,
                .elements = { X(kCutoff), X(kResonance), X(kFilterType), X(kEnvAmount), X(kKeyTrack) } },
              // two screens: the filter envelope, then the amp envelope
              { .name = envName,
                .shortName = envName,
                .elements = { X(kFAttack), X(kFDecay), X(kFSustain), X(kFRelease), X(kAAttack), X(kADecay),
                              X(kASustain), X(kARelease) } },
              { .name = lfo,
                .shortName = lfo,
                .elements = { X(kLfo1Rate), X(kLfo1Pitch), X(kLfo1Cutoff), X(kLfo2Rate), X(kLfo2Shape) } },
              { .name = "Global",
                .shortName = "Global",
                .elements = { G(MorphParamId::kLfo1Wave), G(MorphParamId::kLfo2Wave), G(MorphParamId::kLfoSync),
                              G(MorphParamId::kTune), G(MorphParamId::kFine), G(MorphParamId::kGlideMode),
                              G(MorphParamId::kGlideTime), G(MorphParamId::kVolume) } },
            },
        };
        metadata.layout23 = metadata.layoutFlat;

        // the classic editor's 3 x 3 pages
        const EditorElement E{ .type = EditorElement::Type::kEmpty };
        metadata.layout33 = Patch::Metadata::EditorLayout{
            .sections = {
              { .name = "Morph",
                .shortName = "Morph",
                .subsections = { { .elements = { G(MorphParamId::kMorph), G(MorphParamId::kEdit), E,
                                                 G(MorphParamId::kVelMorph), G(MorphParamId::kLfo2Morph), E,
                                                 G(MorphParamId::kLfo1Wave), G(MorphParamId::kLfo2Wave),
                                                 G(MorphParamId::kLfoSync) } } } },
              { .name = osc,
                .shortName = osc,
                .subsections = { { .elements = { X(kOsc1Shape), X(kOsc2Shape), X(kOsc2Pitch), X(kOsc2Detune), X(kOscMix),
                                                 X(kSub), X(kNoise), X(kDrive), X(kLevel) } } } },
              { .name = flt,
                .shortName = flt,
                .subsections = { { .elements = { X(kCutoff), X(kResonance), X(kFilterType), X(kEnvAmount), X(kKeyTrack), E,
                                                 X(kLfo1Rate), X(kLfo1Pitch), X(kLfo1Cutoff) } } } },
              { .name = "Envelopes",
                .shortName = "Env",
                .subsections = { { .elements = { X(kFAttack), X(kFDecay), X(kFSustain), X(kFRelease), E, E, X(kAAttack),
                                                 X(kADecay), X(kASustain) } } } },
              { .name = "More",
                .shortName = "More",
                .subsections = { { .elements = { X(kARelease), X(kLfo2Rate), X(kLfo2Shape), G(MorphParamId::kTune),
                                                 G(MorphParamId::kFine), G(MorphParamId::kVolume),
                                                 G(MorphParamId::kGlideMode), G(MorphParamId::kGlideTime), E } } } },
            },
        };

        metadata.initDefaultMacros = [](auto& macros)
        {
            using Macro = Patch::Metadata::Macro;
            macros[0] = Macro{ .displayName = "Morph", .modifiers = { { *MorphParamId::kMorph, 1.0f } }, .bipolar = false };
            macros[1] = Macro{ .displayName = "Cutoff",
                               .modifiers = { { idA(kCutoff), 0.5f }, { idB(kCutoff), 0.5f } },
                               .bipolar = true };
            macros[2] = Macro{ .displayName = "Shape",
                               .modifiers = { { idA(kOsc1Shape), 0.5f }, { idB(kOsc1Shape), 0.5f } },
                               .bipolar = true };
            macros[3] = Macro{ .displayName = "Env",
                               .modifiers = { { idA(kEnvAmount), 0.5f }, { idB(kEnvAmount), 0.5f } },
                               .bipolar = true };
            macros[4] = Macro{ .displayName = "LFO Morph",
                               .modifiers = { { *MorphParamId::kLfo2Morph, 1.0f } },
                               .bipolar = false };
            macros[5] = Macro{ .displayName = "Attack",
                               .modifiers = { { idA(kAAttack), 0.5f }, { idB(kAAttack), 0.5f } },
                               .bipolar = true };
            macros[*Patch::SystemMacroId::kVelocity].modifiers = { { *MorphParamId::kVolume, 1.0f } };
        };

        metadata.outputChannels = Patch::Metadata::OutputChannels::kStereo;
    }

  private:
    template<int... Ids>
    static void addSet(sdk::ParamHelper<MorphVoice>& helper, std::integer_sequence<int, Ids...>)
    {
        (addOne<Ids>(helper), ...);
    }

    template<int Id>
    static void addOne(sdk::ParamHelper<MorphVoice>& helper)
    {
        using namespace polysynth::sdk;
        constexpr int k = Id % kSetSize;
        constexpr bool isB = Id >= kSetSize;
        const SetDesc& d = kSet[k];
        Param p;
        p.displayName = std::string(d.name) + (isB ? " B" : " A");
        p.defaultValue = isB ? d.defB : d.defA;
        p.minValue = d.min;
        p.maxValue = d.max;
        p.editCurve = d.exponential ? Param::Curve::kExponential : Param::Curve::kLinear;
        switch (d.fmt)
        {
            case kFmtTime: p.valueFormatter = createTimeFormatter(); break;
            case kFmtFreq: p.valueFormatter = createFrequencyFormatter(); break;
            case kFmtSemi:
                p.valueFormatter = [](const Patch&, Patch::paramvalue_t v)
                { return std::abs(v - std::round(v)) < 0.05f ? fmt::format("{:+d} st", static_cast<int>(std::lround(v)))
                                                              : fmt::format("{:+.1f} st", v); };
                break;
            case kFmtCents: p.valueFormatter = createCentsFormatter(); break;
            case kFmtShape:
                p.valueFormatter = [](const Patch&, Patch::paramvalue_t v)
                {
                    constexpr std::array kNames = { "Tri", "Saw", "Square", "Pulse" };
                    const int i = std::clamp<int>(static_cast<int>(v), 0, 3);
                    const int pct = static_cast<int>(std::lround((v - i) * 100.0f));
                    if (i == 3 || pct == 0)
                    {
                        return std::string(kNames[i]);
                    }
                    if (pct == 100)
                    {
                        return std::string(kNames[i + 1]);
                    }
                    return fmt::format("{}>{} {}%", kNames[i], kNames[i + 1], pct);
                };
                break;
            case kFmtType:
                p.valueFormatter = [](const Patch&, Patch::paramvalue_t v)
                {
                    constexpr std::array kNames = { "LP", "BP", "HP" };
                    const int i = std::clamp<int>(static_cast<int>(v), 0, 2);
                    const int pct = static_cast<int>(std::lround((v - i) * 100.0f));
                    if (i == 2 || pct == 0)
                    {
                        return std::string(kNames[i]);
                    }
                    if (pct == 100)
                    {
                        return std::string(kNames[i + 1]);
                    }
                    return fmt::format("{}>{} {}%", kNames[i], kNames[i + 1], pct);
                };
                break;
            case kFmtBipolar:
                p.valueFormatter = [](const Patch&, Patch::paramvalue_t v)
                { return fmt::format("{:+d}%", static_cast<int>(std::lround(v * 100.0f))); };
                break;
            case kFmtSemiDepth:
                p.valueFormatter = [](const Patch&, Patch::paramvalue_t v)
                { return fmt::format("{:.2f} st", lfoPitchSemis(v)); };
                break;
            case kFmtOctDepth:
                p.valueFormatter = [](const Patch&, Patch::paramvalue_t v)
                { return fmt::format("{:.1f} oct", lfoCutoffOct(v)); };
                break;
            default: p.valueFormatter = createPercentFormatter(); break;
        }
        helper.addParam(Id, std::move(p), SetParam<Id>{});
    }

    // the blend: each setting between its A and B at this voice's morph (times and frequencies on
    // a log scale)
    void blend()
    {
        morphNow = std::clamp(morph + velMorph * velocity_ + lfo2Morph * lfo2Now, 0.0f, 1.0f);
        const float m = morphNow;
        for (int k = 0; k < kSetSize; ++k)
        {
            if (kSet[k].exponential && a[k] > 0.0f && b[k] > 0.0f)
            {
                cur[k] = a[k] * std::exp2(std::log2(b[k] / a[k]) * m);
            }
            else
            {
                cur[k] = a[k] + (b[k] - a[k]) * m;
            }
        }
    }

    // Copy A > B (1) or B > A (2), then back to -: done once, by the first voice, in the patch
    void copySets(long what)
    {
        if (voiceIdx != 0 || (what != 1 && what != 2) || getPatch() == nullptr || copying)
        {
            return;
        }
        copying = true;
        Patch& p = *getPatch();
        for (int k = 0; k < kSetSize; ++k)
        {
            const int from = what == 1 ? idA(k) : idB(k);
            const int to = what == 1 ? idB(k) : idA(k);
            p.setParamValue(to, p.getParamValue(from), Patch::ParamChangeSource::kPatchAssign);
        }
        p.setParamValue(*MorphParamId::kCopy, 0.0f, Patch::ParamChangeSource::kPatchAssign);
        copying = false;
    }

    template<int Id>
    friend struct SetParam;

    int voiceIdx = 0;
    std::array<float, kSetSize> a{};
    std::array<float, kSetSize> b{};
    std::array<float, kSetSize> cur{};

    float morph = 0.0f;
    float velMorph = 0.0f;
    float lfo2Morph = 0.0f;
    int lfo1Wave = 0;
    int lfo2Wave = 1;
    int lfoSync = 0;
    float tuneSemi = 0.0f;
    float fineCents = 0.0f;
    float glideTimeSec = 0.0f;
    float volume = 1.0f;

    bool hasPlayedAnyNote = false;
    float velocity_ = 1.0f;
    float currentNote = 60.0f;
    float targetNote = 60.0f;
    float morphNow = 0.0f;
    float lfo1Now = 0.0f;
    float lfo2Now = 0.0f;
    float liveCutoff = 1000.0f;
    float ph1 = 0.0f, ph2 = 0.0f, subSign = 1.0f;
    float s1 = 0.0f, s2 = 0.0f;
    uint32_t seed = 1u;
    uint32_t noiseState = 0x2545F491u;
    Lfo lfo1, lfo2;
    Env amp, fenv;

    static inline bool copying = false;
};

template<int Id>
void SetParam<Id>::operator()(MorphVoice& v, Patch::optional_paramvalue_t val) const
{
    v.setMorphed(Id, *val);
}

} // namespace

} // namespace polysynth

PSYN_REGISTER_CPP_VOICE(polysynth::MorphVoice)
