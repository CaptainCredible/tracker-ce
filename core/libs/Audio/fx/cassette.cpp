#include "cassette.h"

#include <cmath>

namespace cassette
{
namespace
{
// Constants of the tape model (from LarkOS). The tape sits at a nominal 256 samples of delay; wow
// and flutter move the read head around it.
constexpr float kFs = 44117.64706f; // AUDIO_SAMPLE_RATE_EXACT, as the master Cassette used
constexpr float kTwoPi = 6.28318530718f;
constexpr int kControlInterval = 16;
constexpr float kNominalDelay = 256.0f;
constexpr float kMinDelay = 2.0f;
constexpr float kMaxDelay = 1020.0f;

constexpr float kWowMaxSeconds = 0.0025f;      // about 2.5 ms of delay modulation at Wow 100
constexpr float kFlutterMaxSeconds = 0.00025f; // about 0.25 ms at Flutter 100
constexpr float kWowRate1 = 0.9f / kFs, kWowRate2 = 1.37f / kFs;
constexpr float kFlutterRate1 = 7.3f / kFs, kFlutterRate2 = 12.9f / kFs;
constexpr float kDriftAmount = 6.0f; // slow random drift, in units of the wow depth
constexpr float kDriftSmooth = 0.00032f;
// Stereo 100: phase offset of head B's four LFOs (wow 1, wow 2, flutter 1, flutter 2), in cycles
constexpr float kStereoPhase[4] = { 0.5f, 0.37f, 0.5f, 0.29f };
constexpr float kStereoSpread = 1.0f; // Stereo 100 widens the A/B difference by 1 + this (2x)

constexpr float kBias = 0.12f;           // asymmetric saturation: even harmonics
constexpr float kBiasOut = 0.11949044f;  // padeTanh(kBias), removed so silence stays silent
constexpr float kProbe = 0.16f;          // level at which the makeup keeps the gain constant
constexpr float kProbeRef = 0.15417100f; // padeTanh(kBias + kProbe) - kBiasOut
constexpr float kClip = 3.2f;

constexpr float kHighCutMaxHz = 16000.0f;
constexpr float kHighCutRange = 0.09f; // High cut 100 -> 16 kHz * 0.09 = 1.44 kHz
constexpr float kLowCutMinHz = 15.0f;
constexpr float kLowCutRangeHz = 420.0f; // Low cut 100 -> 435 Hz

constexpr float kHissMax = 0.02f;
constexpr float kDropoutMaxChance = 0.00035f; // per sample, at Dropout 100
constexpr float kDropoutSmoothSeconds = 0.004f;

inline float padeTanh(float x)
{
    const float x2 = x * x;
    return (x2 + 27.0f) * x / (9.0f * x2 + 27.0f);
}

// sin(2 pi phase), phase 0..1: a folded triangle shaped by an odd polynomial.
inline float lfoSine(float phase)
{
    float t = (phase - 0.5f) * 4.0f;
    if (t > 1.0f)
        t = 2.0f - t;
    else if (t < -1.0f)
        t = -2.0f - t;
    const float t2 = t * t;
    return -t * (1.5707963f + t2 * (-0.64596409f + t2 * (0.07969262f - t2 * 0.0046818f)));
}

inline float wrapPhase(float x)
{
    return x >= 1.0f ? x - 1.0f : x;
}

inline float nextRandom(Machine& m) // 0..1
{
    m.rng ^= m.rng << 13;
    m.rng ^= m.rng >> 17;
    m.rng ^= m.rng << 5;
    return (float)(m.rng >> 8) * (1.0f / 16777216.0f);
}

// The read head: 4-point Hermite interpolation between tape samples, readDelay behind writeIdx.
inline float readTape(const float* tape, uint32_t writeIdx, float readDelay)
{
    const float pos = (float)(writeIdx + kTapeLength) - readDelay;
    const uint32_t i = (uint32_t)pos;
    const float f = pos - (float)i;
    const float ym1 = tape[(i - 1) & (kTapeLength - 1)], y0 = tape[i & (kTapeLength - 1)],
                y1 = tape[(i + 1) & (kTapeLength - 1)], y2 = tape[(i + 2) & (kTapeLength - 1)];
    const float c1 = 0.5f * (y1 - ym1);
    const float c3 = 1.5f * (y0 - y1) + 0.5f * (y2 - ym1);
    const float c2 = ym1 - y0 + c1 - c3;
    return ((c3 * f + c2) * f + c1) * f + y0;
}

inline float saturate(const Machine& m, float x)
{
    const float u = kBias + m.driveGain * x;
    float y;
    if (u < -kClip)
        y = -1.0f - kBiasOut;
    else if (u > kClip)
        y = 1.0f - kBiasOut;
    else
        y = padeTanh(u) - kBiasOut;
    return m.makeup * y;
}

// The transport: every 16 samples, a new target delay for each head, which it glides to.
void transport(Machine& m)
{
    m.drift += ((nextRandom(m) * 2.0f - 1.0f) * 0.25f - m.drift) * kDriftSmooth;
    const float rates[4] = { kWowRate1, kWowRate2, kFlutterRate1, kFlutterRate2 };
    for (int i = 0; i < 4; i++)
    {
        m.phase[i] += rates[i] * kControlInterval;
        if (m.phase[i] >= 1.0f)
            m.phase[i] -= 1.0f;
    }
    float target = kNominalDelay +
                   (lfoSine(m.phase[0]) * 0.7f + lfoSine(m.phase[1]) * 0.3f) * m.wowDepth +
                   (lfoSine(m.phase[2]) * 0.6f + lfoSine(m.phase[3]) * 0.4f) * m.flutterDepth +
                   m.drift * m.wowDepth * kDriftAmount;
    target = fminf(fmaxf(target, kMinDelay), kMaxDelay);
    m.delayStep = (target - m.delay) * (1.0f / kControlInterval);

    const float s = m.current.stereo;
    if (s > 0.0f)
    {
        // Head B: the same LFOs shifted in phase, and its own drift, both growing with Stereo.
        m.driftB += ((nextRandom(m) * 2.0f - 1.0f) * 0.25f - m.driftB) * kDriftSmooth;
        const float driftMix = m.drift + (m.driftB - m.drift) * s;
        float targetB = kNominalDelay +
                        (lfoSine(wrapPhase(m.phase[0] + s * kStereoPhase[0])) * 0.7f +
                         lfoSine(wrapPhase(m.phase[1] + s * kStereoPhase[1])) * 0.3f) *
                          m.wowDepth +
                        (lfoSine(wrapPhase(m.phase[2] + s * kStereoPhase[2])) * 0.6f +
                         lfoSine(wrapPhase(m.phase[3] + s * kStereoPhase[3])) * 0.4f) *
                          m.flutterDepth +
                        driftMix * m.wowDepth * kDriftAmount;
        // Push the two heads apart around their middle: the pitch difference between the sides
        // grows to 2x at Stereo 100, while their average motion stays the same.
        const float mid = 0.5f * (target + targetB);
        const float side = 0.5f * (target - targetB) * (1.0f + kStereoSpread * s);
        target = fminf(fmaxf(mid + side, kMinDelay), kMaxDelay);
        targetB = fminf(fmaxf(mid - side, kMinDelay), kMaxDelay);
        m.delayStep = (target - m.delay) * (1.0f / kControlInterval);
        m.delayStepB = (targetB - m.delayB) * (1.0f / kControlInterval);
    }
    else
    {
        // Stereo 0: head B shadows head A, so turning Stereo up starts from the same place.
        m.driftB = m.drift;
        m.delayB = m.delay;
        m.delayStepB = m.delayStep;
    }
}
} // namespace

void init(Machine& m)
{
    m = Machine{};
    m.driveGain = 1.0f;
    m.makeup = 1.0f;
    m.highCutCoef = 1.0f;
    m.delay = m.delayB = kNominalDelay;
    m.dropoutGain = m.dropoutTarget = 1.0f;
    m.rng = 0x12345678u;
}

void setParams(Machine& m, const Params& p)
{
    m.current = p;
    m.wowDepth = p.wow * kWowMaxSeconds * kFs;
    m.flutterDepth = p.flutter * kFlutterMaxSeconds * kFs;

    m.driveGain = 1.0f + 11.0f * p.drive;
    const float probe = kBias + kProbe * m.driveGain;
    m.makeup =
      probe >= kClip ? kProbeRef / (1.0f - kBiasOut) : kProbeRef / (padeTanh(probe) - kBiasOut);

    const float highCutHz = kHighCutMaxHz * powf(kHighCutRange, p.highCut);
    m.highCutCoef = fmaxf(0.0f, 1.0f - expf(-kTwoPi * highCutHz / kFs));
    const float lowCutHz = kLowCutMinHz + kLowCutRangeHz * p.lowCut * p.lowCut;
    m.lowCutCoef = fmaxf(0.0f, 1.0f - expf(-kTwoPi * lowCutHz / kFs));

    m.hissLevel = p.hiss * p.hiss * kHissMax;
    m.dropoutChance = p.dropout * p.dropout * kDropoutMaxChance;
    m.dropoutSmooth = 1.0f - expf(-1.0f / (kFs * kDropoutSmoothSeconds));
}

void process(Machine& m, float* tape, float* l, float* r, uint32_t n)
{
    float* tapeL = tape;
    float* tapeR = tape + kTapeLength;
    const bool stereo = r != nullptr;
    const float wet = m.current.wet;
    const float stereoAmount = m.current.stereo;

    for (uint32_t s = 0; s < n; s++)
    {
        const float inL = l[s];
        const float inR = stereo ? r[s] : inL;

        // Into the head: saturation, written to the tape.
        tapeL[m.writeIdx] = saturate(m, inL);
        if (stereo)
            tapeR[m.writeIdx] = saturate(m, inR);

        if (m.controlCountdown == 0)
        {
            transport(m);
            m.controlCountdown = kControlInterval - 1;
        }
        else
        {
            m.controlCountdown--;
        }
        m.delay += m.delayStep;
        m.delayB += m.delayStepB;

        // Left is read by head A, right by head B, so the sides wobble apart without mixing two
        // copies (no comb filtering, no level change).
        float outL = readTape(tapeL, m.writeIdx, m.delay);
        float outR = stereo ? readTape(tapeR, m.writeIdx, m.delayB) : 0.0f;
        m.writeIdx = (m.writeIdx + 1) & (kTapeLength - 1);

        // High cut, then low cut.
        m.highCutL += m.highCutCoef * (outL - m.highCutL);
        m.lowCutL += m.lowCutCoef * (m.highCutL - m.lowCutL);
        outL = m.highCutL - m.lowCutL;
        if (stereo)
        {
            m.highCutR += m.highCutCoef * (outR - m.highCutR);
            m.lowCutR += m.lowCutCoef * (m.highCutR - m.lowCutR);
            outR = m.highCutR - m.lowCutR;
        }

        // Hiss: tilted noise, the same on both sides at Stereo 0, independent at Stereo 100.
        if (m.hissLevel > 0.0f)
        {
            const float nA = nextRandom(m) * 2.0f - 1.0f;
            m.hissState += (nA - m.hissState) * 0.4f;
            const float h = (nA - m.hissState * 0.6f) * m.hissLevel;
            outL += h;
            if (stereo)
            {
                if (stereoAmount > 0.0f)
                {
                    const float nB = nextRandom(m) * 2.0f - 1.0f;
                    m.hissStateB += (nB - m.hissStateB) * 0.4f;
                    const float hB = (nB - m.hissStateB * 0.6f) * m.hissLevel;
                    outR += h + (hB - h) * stereoAmount;
                }
                else
                {
                    outR += h;
                }
            }
        }

        // Dropouts: worn oxide, dips of 25 to 95 % (at Dropout 100) lasting 5 to 50 ms.
        if (m.dropoutHold < 1)
        {
            m.dropoutTarget = 1.0f;
            if (m.dropoutChance > 0.0f && m.dropoutChance > nextRandom(m))
            {
                const float depth = nextRandom(m);
                const float length = nextRandom(m);
                m.dropoutTarget = 1.0f - (depth * 0.7f + 0.25f) * m.current.dropout;
                m.dropoutHold = (int32_t)(kFs * (0.005f + length * 0.045f));
            }
        }
        else
        {
            m.dropoutHold--;
        }
        m.dropoutGain += m.dropoutSmooth * (m.dropoutTarget - m.dropoutGain);

        l[s] = inL + (m.dropoutGain * outL - inL) * wet;
        if (stereo)
            r[s] = inR + (m.dropoutGain * outR - inR) * wet;
    }
}

} // namespace cassette
