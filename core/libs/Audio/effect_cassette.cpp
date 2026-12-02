#include "effect_cassette.h"
#include "mtStructs.h"
#include <cmath>
#include <cstring>

// Constants of the tape model. The tape sits at a nominal 256 samples of delay; wow and flutter
// move the read head around it.
namespace
{
constexpr float kTwoPi = 6.28318530718f;
constexpr float kNominalDelay = 256.0f;
constexpr float kMinDelay = 2.0f;
constexpr float kMaxDelay = 1020.0f;

constexpr float kWowMaxSeconds = 0.0025f;     // about 2.5 ms of delay modulation at Wow 100
constexpr float kFlutterMaxSeconds = 0.00025f; // about 0.25 ms at Flutter 100
constexpr float kWowHz1 = 0.9f, kWowHz2 = 1.37f;
constexpr float kFlutterHz1 = 7.3f, kFlutterHz2 = 12.9f;
constexpr float kDriftAmount = 6.0f; // slow random drift, in units of the wow depth
constexpr float kDriftSmooth = 0.00032f;

constexpr float kBias = 0.12f;          // asymmetric saturation: even harmonics
constexpr float kBiasOut = 0.11949044f; // padeTanh(kBias), removed so silence stays silent
constexpr float kProbe = 0.16f;         // level at which the makeup keeps the gain constant
constexpr float kProbeRef = 0.15417100f; // padeTanh(kBias + kProbe) - kBiasOut
constexpr float kClip = 3.2f;

constexpr float kHighCutMaxHz = 16000.0f;
constexpr float kHighCutRange = 0.09f; // High cut 100 -> 16 kHz * 0.09 = 1.44 kHz
constexpr float kLowCutMinHz = 15.0f;
constexpr float kLowCutRangeHz = 420.0f; // Low cut 100 -> 435 Hz

constexpr float kHissMax = 0.02f;
constexpr float kDropoutMaxChance = 0.00035f; // per sample, at Dropout 100
constexpr float kDropoutSmoothSeconds = 0.004f;

constexpr float kFs = AUDIO_SAMPLE_RATE_EXACT;
constexpr float kFromInt16 = 1.0f / 32768.0f;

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

inline int16_t toInt16(float x)
{
    if (x >= 1.0f)
        return 32767;
    if (x <= -1.0f)
        return -32767;
    const float s = x * 32767.0f;
    return (int16_t)(s < 0.0f ? s - 0.5f : s + 0.5f);
}
} // namespace

bool AudioEffectCassette::Params::operator==(const Params& o) const
{
    return drive == o.drive && wow == o.wow && flutter == o.flutter && lowCut == o.lowCut &&
           highCut == o.highCut && hiss == o.hiss && dropout == o.dropout && wet == o.wet;
}

AUDIO_CORE_FLASH void AudioEffectCassette::recalc(const Params& p)
{
    wowDepth = p.wow * kWowMaxSeconds * kFs;
    flutterDepth = p.flutter * kFlutterMaxSeconds * kFs;
    wowRate1 = kWowHz1 / kFs;
    wowRate2 = kWowHz2 / kFs;
    flutterRate1 = kFlutterHz1 / kFs;
    flutterRate2 = kFlutterHz2 / kFs;

    driveGain = 1.0f + 11.0f * p.drive;
    const float probe = kBias + kProbe * driveGain;
    makeup = probe >= kClip ? kProbeRef / (1.0f - kBiasOut) : kProbeRef / (padeTanh(probe) - kBiasOut);

    const float highCutHz = kHighCutMaxHz * powf(kHighCutRange, p.highCut);
    highCutCoef = fmaxf(0.0f, 1.0f - expf(-kTwoPi * highCutHz / kFs));
    const float lowCutHz = kLowCutMinHz + kLowCutRangeHz * p.lowCut * p.lowCut;
    lowCutCoef = fmaxf(0.0f, 1.0f - expf(-kTwoPi * lowCutHz / kFs));

    hissLevel = p.hiss * p.hiss * kHissMax;
    dropoutChance = p.dropout * p.dropout * kDropoutMaxChance;
    dropoutSmooth = 1.0f - expf(-1.0f / (kFs * kDropoutSmoothSeconds));
}

AUDIO_CORE_FLASH void AudioEffectCassette::reset()
{
    memset(tapeL, 0, sizeof(tapeL));
    memset(tapeR, 0, sizeof(tapeR));
    highCutL = highCutR = lowCutL = lowCutR = 0.0f;
    needsReset = false;
}

AUDIO_CORE_RAM float AudioEffectCassette::nextRandom()
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (float)(rng >> 8) * (1.0f / 16777216.0f);
}

AUDIO_CORE_RAM void AudioEffectCassette::processSample(float inL, float inR, float& outL, float& outR)
{
    // Into the head: saturation, written to the tape.
    auto saturate = [this](float x) {
        const float u = kBias + driveGain * x;
        float y;
        if (u < -kClip)
            y = -1.0f - kBiasOut;
        else if (u > kClip)
            y = 1.0f - kBiasOut;
        else
            y = padeTanh(u) - kBiasOut;
        return makeup * y;
    };
    tapeL[writeIdx] = saturate(inL);
    tapeR[writeIdx] = saturate(inR);

    // The transport: every 16 samples, a new target delay that the read head glides to.
    if (controlCountdown == 0)
    {
        drift += ((nextRandom() * 2.0f - 1.0f) * 0.25f - drift) * kDriftSmooth;
        const float rates[4] = { wowRate1, wowRate2, flutterRate1, flutterRate2 };
        for (int i = 0; i < 4; i++)
        {
            phase[i] += rates[i] * kControlInterval;
            if (phase[i] >= 1.0f)
                phase[i] -= 1.0f;
        }
        float target = kNominalDelay +
                       (lfoSine(phase[0]) * 0.7f + lfoSine(phase[1]) * 0.3f) * wowDepth +
                       (lfoSine(phase[2]) * 0.6f + lfoSine(phase[3]) * 0.4f) * flutterDepth +
                       drift * wowDepth * kDriftAmount;
        target = fminf(fmaxf(target, kMinDelay), kMaxDelay);
        delayStep = (target - delay) * (1.0f / kControlInterval);
        controlCountdown = kControlInterval - 1;
    }
    else
    {
        controlCountdown--;
    }
    delay += delayStep;

    // The read head: 4-point Hermite interpolation between tape samples.
    const float pos = (float)(writeIdx + kTapeLength) - delay;
    const uint32_t i = (uint32_t)pos;
    const float f = pos - (float)i;
    const uint32_t im1 = (i - 1) & (kTapeLength - 1), i0 = i & (kTapeLength - 1),
                   i1 = (i + 1) & (kTapeLength - 1), i2 = (i + 2) & (kTapeLength - 1);
    auto hermite = [f](float ym1, float y0, float y1, float y2) {
        const float c1 = 0.5f * (y1 - ym1);
        const float c3 = 1.5f * (y0 - y1) + 0.5f * (y2 - ym1);
        const float c2 = ym1 - y0 + c1 - c3;
        return ((c3 * f + c2) * f + c1) * f + y0;
    };
    float l = hermite(tapeL[im1], tapeL[i0], tapeL[i1], tapeL[i2]);
    float r = hermite(tapeR[im1], tapeR[i0], tapeR[i1], tapeR[i2]);
    writeIdx = (writeIdx + 1) & (kTapeLength - 1);

    // High cut, then low cut.
    highCutL += highCutCoef * (l - highCutL);
    highCutR += highCutCoef * (r - highCutR);
    lowCutL += lowCutCoef * (highCutL - lowCutL);
    lowCutR += lowCutCoef * (highCutR - lowCutR);
    l = highCutL - lowCutL;
    r = highCutR - lowCutR;

    // Hiss: tilted noise, the same on both sides.
    if (hissLevel > 0.0f)
    {
        const float n = nextRandom() * 2.0f - 1.0f;
        hissState += (n - hissState) * 0.4f;
        const float h = (n - hissState * 0.6f) * hissLevel;
        l += h;
        r += h;
    }

    // Dropouts: worn oxide, dips of 25 to 95 % (at Dropout 100) lasting 5 to 50 ms.
    if (dropoutHold < 1)
    {
        dropoutTarget = 1.0f;
        if (dropoutChance > 0.0f && dropoutChance > nextRandom())
        {
            const float depth = nextRandom();
            const float length = nextRandom();
            dropoutTarget = 1.0f - (depth * 0.7f + 0.25f) * current.dropout;
            dropoutHold = (int)(kFs * (0.005f + length * 0.045f));
        }
    }
    else
    {
        dropoutHold--;
    }
    dropoutGain += dropoutSmooth * (dropoutTarget - dropoutGain);

    outL = inL + (dropoutGain * l - inL) * current.wet;
    outR = inR + (dropoutGain * r - inR) * current.wet;
}

AUDIO_CORE_RAM void AudioEffectCassette::update(void)
{
    const auto& cfg = mtConfig.common;
    const Params p{ cfg.cassetteDrive / 100.0f,   cfg.cassetteWow / 100.0f,
                    cfg.cassetteFlutter / 100.0f, cfg.cassetteLowCut / 100.0f,
                    cfg.cassetteHighCut / 100.0f, cfg.cassetteHiss / 100.0f,
                    cfg.cassetteDropout / 100.0f, cfg.cassetteWet / 100.0f };

    // Off: the mix goes straight through, bit for bit.
    if (!cfg.cassetteEnable || p.wet <= 0.0f)
    {
        needsReset = true;
        for (unsigned ch = 0; ch < 2; ch++)
        {
            audio_block_t* block = receiveReadOnly(ch);
            if (block)
            {
                transmit(block, ch);
                release(block);
            }
        }
        return;
    }

    audio_block_t* left = receiveWritable(0);
    audio_block_t* right = receiveWritable(1);
    if (!left && !right)
    {
        // Silence in, silence out; the tape is wiped before the next sound.
        needsReset = true;
        return;
    }
    if (!left || !right)
    {
        audio_block_t*& missing = left ? right : left;
        missing = allocate();
        if (!missing)
        {
            audio_block_t* present = left ? left : right;
            transmit(present, left ? 0 : 1);
            release(present);
            return;
        }
        memset(missing->data, 0, sizeof(missing->data));
    }

    if (needsReset)
        reset();
    if (!hasParams || !(p == current))
    {
        current = p;
        hasParams = true;
        recalc(p);
    }

    for (int n = 0; n < AUDIO_BLOCK_SAMPLES; n++)
    {
        float outL, outR;
        processSample(left->data[n] * kFromInt16, right->data[n] * kFromInt16, outL, outR);
        left->data[n] = toInt16(outL);
        right->data[n] = toInt16(outR);
    }

    transmit(left, 0);
    transmit(right, 1);
    release(left);
    release(right);
}
