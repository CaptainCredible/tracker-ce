#include "speechChip.h"

#include <cmath>

namespace speechchip
{
namespace
{
constexpr float kFs = 44117.64706f; // AUDIO_SAMPLE_RATE_EXACT
constexpr int kRing = 1024;         // the chip-rate input, pre-emphasised (46 ms at 22 kHz)
constexpr float kEmphasis = 0.9375f;
constexpr int kFactor[kRateCount] = { 6, 4, 2 };       // down from 44.1 kHz
constexpr int kWindow[kRateCount] = { 170, 256, 512 }; // the analysis window: 23 ms
constexpr int kPitchStride[kRateCount] = { 1, 2, 4 };  // the pitch detector runs at 5.5-7.4 kHz
constexpr int kPitchWindow = 96;
constexpr int kMaxPitchLag = 123; // 60 Hz at 7.35 kHz

struct Memory
{
    float ring[kRing];
    float k[kMaxOrder];     // the synthesis filter's reflection coefficients, quantised
    float b[kMaxOrder + 1]; // its lattice's backward values
    float gain;
    float period; // the buzz's, in chip-rate samples; 0: unvoiced
    float phase;
    float acc, pre, de, hold, tone;
    int32_t accCount, frameCount, write, order;
    uint32_t seed;
    // CE-CC 1.1.74: EXCITE NOTE's voices: on, the note's pitch and where the voice is now (log2 Hz;
    // 0: never played), its period this block (chip-rate samples) and phase
    uint8_t voiceOn[kMaxVoices];
    float voiceTarget[kMaxVoices], voicePitch[kMaxVoices], voicePeriod[kMaxVoices], voicePhase[kMaxVoices];
    float voiceGain; // 1 / sqrt(voices on): the chord about as loud as one note
};
static_assert(sizeof(Memory) <= kMemoryBytes, "the SpeechChip fits the slot's delay line");
static_assert((kPitchWindow + kMaxPitchLag) * 4 < kRing && kWindow[k22k] < kRing, "the analysis' reach");

inline float at(const Memory& m, int back)
{
    return m.ring[(m.write - back) & (kRing - 1)];
}

// sin(pi p)^2 for p in 0..1 (Bhaskara's sine)
inline float hann(float p)
{
    const float q = p * (1.0f - p);
    const float s = 16.0f * q / (5.0f - 4.0f * q);
    return s * s;
}

inline float random(uint32_t& seed)
{
    seed = seed * 1664525u + 1013904223u;
    return static_cast<int32_t>(seed) * (1.0f / 2147483648.0f);
}

// A reflection coefficient to BITS: evenly spaced in its arcsine, as chips stored them.
float quantise(float k, int bits)
{
    const float half = static_cast<float>(1 << (bits - 1));
    const float theta = std::asin(k) * (2.0f / 3.1415927f);
    const float q = std::round(theta * half) / half;
    const float out = std::sin(q * (3.1415927f / 2.0f));
    return out > 0.995f ? 0.995f : out < -0.995f ? -0.995f : out;
}

// YIN on the chip-rate input: the period in chip-rate samples, or 0 when nothing is pitched.
float detectPitch(const Memory& m, Rate rate)
{
    const int stride = kPitchStride[rate];
    const float fe = kFs / kFactor[rate] / stride;
    const int minLag = fe / 800.0f < 2.0f ? 2 : static_cast<int>(fe / 800.0f);
    int maxLag = static_cast<int>(fe / 60.0f);
    maxLag = maxLag > kMaxPitchLag ? kMaxPitchLag : maxLag;
    float d[kMaxPitchLag + 1];
    float running = 0.0f;
    for (int lag = 1; lag <= maxLag; lag++)
    {
        float sum = 0.0f;
        for (int j = 0; j < kPitchWindow; j++)
        {
            const float diff = at(m, 1 + j * stride) - at(m, 1 + (j + lag) * stride);
            sum += diff * diff;
        }
        running += sum;
        d[lag] = running > 0.0f ? sum * lag / running : 1.0f;
    }
    for (int lag = minLag; lag <= maxLag; lag++)
    {
        if (d[lag] < 0.25f)
        {
            while (lag < maxLag && d[lag + 1] < d[lag])
                lag++;
            float period = static_cast<float>(lag);
            if (lag > 1 && lag < maxLag)
            {
                const float a = d[lag - 1], b = d[lag], c = d[lag + 1];
                const float den = a - 2.0f * b + c;
                if (den > 0.0f)
                    period += 0.5f * (a - c) / den;
            }
            return period * stride;
        }
    }
    return 0.0f;
}

// A frame: the input's filter (Levinson-Durbin on the windowed autocorrelation), its level, its pitch.
void analyse(Memory& m, const Params& p)
{
    const int n = kWindow[p.rate];
    const int order = p.order < 1 ? 1 : p.order > kMaxOrder ? kMaxOrder : p.order;
    float r[kMaxOrder + 1];
    for (int lag = 0; lag <= order; lag++)
    {
        float sum = 0.0f;
        for (int j = 0; j + lag < n; j++)
        {
            const float a = at(m, n - j) * hann((j + 0.5f) / n);
            const float b = at(m, n - j - lag) * hann((j + lag + 0.5f) / n);
            sum += a * b;
        }
        r[lag] = sum;
    }
    if (r[0] < n * 1.0e-8f) // silence
    {
        m.gain = 0.0f;
        return;
    }
    r[0] *= 1.0001f; // a touch of white noise keeps the recursion stable

    float a[kMaxOrder + 1] = { 1.0f };
    float err = r[0];
    float kept = 1.0f; // the quantised filter's prediction gain
    for (int i = 1; i <= order; i++)
    {
        float acc = r[i];
        for (int j = 1; j < i; j++)
            acc += a[j] * r[i - j];
        float k = -acc / err;
        k = k > 0.999f ? 0.999f : k < -0.999f ? -0.999f : k;
        float next[kMaxOrder + 1];
        for (int j = 1; j < i; j++)
            next[j] = a[j] + k * a[i - j];
        for (int j = 1; j < i; j++)
            a[j] = next[j];
        a[i] = k;
        err *= 1.0f - k * k;
        const float kq = quantise(k, p.bits);
        m.k[i - 1] = kq;
        kept *= 1.0f - kq * kq;
    }
    if (order != m.order)
    {
        for (float& v : m.b)
            v = 0.0f;
        m.order = order;
    }
    // the window's mean square is 3/8; the excitation has unit power
    const float power = r[0] / (n * 0.375f);
    m.gain = std::sqrt(power * kept);

    m.period = p.excite == kTrack ? detectPitch(m, p.rate) : 0.0f;
}

// One chip-rate sample of the excitation through the lattice.
float synthesise(Memory& m, const Params& p)
{
    float period = 0.0f;
    const float chipRate = kFs / kFactor[p.rate];
    if (p.excite == kBuzz)
        period = chipRate / (110.0f * std::exp2(p.tune / 12.0f));
    else if (p.excite == kTrack && m.period > 0.0f)
        period = m.period / std::exp2(p.tune / 12.0f);

    float ex;
    if (p.excite == kNote) // a pulse a period from each voice on (none: silent between notes)
    {
        ex = 0.0f;
        for (int v = 0; v < kMaxVoices; v++)
        {
            if (!m.voiceOn[v])
                continue;
            const float per = m.voicePeriod[v];
            m.voicePhase[v] += 1.0f;
            if (m.voicePhase[v] >= per)
            {
                m.voicePhase[v] -= per;
                if (m.voicePhase[v] >= per)
                    m.voicePhase[v] = 0.0f;
                ex += std::sqrt(per);
            }
        }
        ex *= m.voiceGain;
    }
    else if (period > 0.0f)
    {
        period = period < 2.0f ? 2.0f : period;
        m.phase += 1.0f;
        ex = 0.0f;
        if (m.phase >= period)
        {
            m.phase -= period;
            if (m.phase >= period)
                m.phase = 0.0f;
            ex = std::sqrt(period); // a pulse a period: unit power
        }
    }
    else
    {
        ex = random(m.seed) * 1.7320508f; // unit power
    }

    float f = m.gain * ex;
    for (int i = m.order - 1; i >= 0; i--)
    {
        f -= m.k[i] * m.b[i];
        m.b[i + 1] = m.k[i] * f + m.b[i];
    }
    m.b[0] = f;
    m.de = f + kEmphasis * m.de;
    return m.de;
}
} // namespace

// CE-CC 1.1.74: EXCITE NOTE's voices for this block. A voice keeps its note while it is held; a new
// note takes the free voice nearest to it (a voice never played starts on it) and slides from there.
static void voices(Memory& m, const Params& p, float chipRate, uint32_t n)
{
    const int poly = p.poly < 1 ? 1 : p.poly > kMaxVoices ? kMaxVoices : p.poly;
    const int count = p.noteCount < poly ? (p.noteCount < 0 ? 0 : p.noteCount) : poly;
    const float* hz = p.notesHz + (p.noteCount > count ? p.noteCount - count : 0);
    float want[kMaxVoices];
    bool placed[kMaxVoices];
    for (int j = 0; j < count; j++)
    {
        want[j] = std::log2(hz[j] > 1.0f ? hz[j] : 1.0f);
        placed[j] = false;
    }
    for (int v = 0; v < kMaxVoices; v++) // keep the voices whose note is still wanted
    {
        if (!m.voiceOn[v])
            continue;
        m.voiceOn[v] = 0;
        for (int j = 0; j < count && v < poly; j++)
        {
            if (!placed[j] && std::fabs(want[j] - m.voiceTarget[v]) < 1e-4f)
            {
                placed[j] = true;
                m.voiceOn[v] = 1;
                break;
            }
        }
    }
    for (int j = 0; j < count; j++) // the new notes
    {
        if (placed[j])
            continue;
        int best = -1;
        float bestDist = 1e9f;
        for (int v = 0; v < poly; v++)
        {
            if (m.voiceOn[v])
                continue;
            const float d = m.voicePitch[v] > 0.0f ? std::fabs(m.voicePitch[v] - want[j]) : 1e6f;
            if (d < bestDist)
            {
                bestDist = d;
                best = v;
            }
        }
        if (best < 0)
            break;
        m.voiceOn[best] = 1;
        m.voiceTarget[best] = want[j];
        if (p.glide <= 0.0f || m.voicePitch[best] <= 0.0f)
            m.voicePitch[best] = want[j];
    }
    // slide: about there after glide (three time constants)
    const float k = p.glide > 0.0f ? 1.0f - std::exp(-3.0f * n / (p.glide * kFs)) : 1.0f;
    const float tune = p.tune / 12.0f;
    int on = 0;
    for (int v = 0; v < kMaxVoices; v++)
    {
        if (!m.voiceOn[v])
            continue;
        on++;
        m.voicePitch[v] += (m.voiceTarget[v] - m.voicePitch[v]) * k;
        const float per = chipRate / std::exp2(m.voicePitch[v] + tune);
        m.voicePeriod[v] = per < 2.0f ? 2.0f : per;
    }
    m.voiceGain = on > 0 ? 1.0f / std::sqrt(static_cast<float>(on)) : 0.0f;
}

void process(void* memory, const Params& p, float* l, float* r, uint32_t n)
{
    Memory& m = *static_cast<Memory*>(memory);
    const int factor = kFactor[p.rate];
    const float chipRate = kFs / factor;
    int hop = static_cast<int>(chipRate / (p.frameRate > 1.0f ? p.frameRate : 1.0f));
    hop = hop < 1 ? 1 : hop;
    const float toneCoef = 1.0f - std::exp(-6.2831853f * p.tone / kFs);
    if (m.order == 0)
        m.order = 1; // fresh: silence until the first frame
    if (p.excite == kNote)
        voices(m, p, chipRate, n);

    for (uint32_t i = 0; i < n; i++)
    {
        const float dryL = l[i], dryR = r != nullptr ? r[i] : dryL;
        m.acc += r != nullptr ? 0.5f * (dryL + dryR) : dryL;
        if (++m.accCount >= factor)
        {
            const float v = m.acc / factor;
            m.acc = 0.0f;
            m.accCount = 0;
            m.ring[m.write] = v - kEmphasis * m.pre;
            m.pre = v;
            m.write = (m.write + 1) & (kRing - 1);
            if (++m.frameCount >= hop)
            {
                m.frameCount = 0;
                analyse(m, p);
            }
            const float y = synthesise(m, p);
            m.hold = y > 4.0f ? 4.0f : y < -4.0f ? -4.0f : y; // held to the next: the chip's DAC
        }
        m.tone += toneCoef * (m.hold - m.tone);
        const float y = m.tone * p.level;
        l[i] = p.mix * y + (1.0f - p.mix) * dryL;
        if (r != nullptr)
            r[i] = p.mix * y + (1.0f - p.mix) * dryR;
    }
}

} // namespace speechchip
