#include "shifter.h"

#include <cmath>

namespace shifter
{
namespace
{
constexpr int kRing = 3072;             // input history, 70 ms: four of the longest period
constexpr int kGrains = 8;              // grains sounding at once at most (an octave up, formant down)
constexpr float kMaxPeriod = 700.0f;    // 63 Hz
constexpr float kMinPeriod = 40.0f;     // 1.1 kHz
constexpr float kUnvoicedPeriod = 300.0f; // the grains' spacing when nothing is pitched
// The detector: YIN on every 4th sample (11 kHz), 96 of them (35 ms), lags up to the longest period.
constexpr int kStride = 4, kWindow = 96, kMinLag = 10, kMaxLag = 175;
constexpr int kRefineWindow = 384;
// BETTER: twice the window (70 ms), each point the average of 8 samples (a low pass, so a mix's top
// doesn't mislead it), a stricter threshold, the period the median of the last three, and the pitch
// held through up to three unpitched looks (17 ms).
constexpr int kBetterWindow = 192;
constexpr int kBetterRefineWindow = 768;
constexpr int kBetterHold = 3;

struct Grain
{
    float back;  // its read position, samples behind the write position
    float phase; // 0..1 through it
    float step;  // phase a sample; 0: free
    float rate;  // input samples read a sample: the formant shift
};

struct Memory
{
    Grain grain[kGrains];
    float period;    // samples (smoothed); 0 before the first block
    float countdown; // samples to the next grain
    float markBack;  // the last grain's centre in the input, samples behind the write position
    float voiced;    // 1 while the detector finds a pitch
    int32_t write;
    uint32_t seed;
    uint32_t blocks;
    float last[2];  // BETTER: the last two periods found, for the median
    int32_t missed; // BETTER: unpitched looks in a row
    int16_t ring[kRing];
    float low[kBetterWindow + kMaxLag]; // BETTER: the low-passed, decimated input
};
static_assert(sizeof(Memory) <= kMemoryBytes, "the Shifter fits the slot's delay line");
static_assert(kMaxLag * kStride <= kMaxPeriod && (kBetterWindow + kMaxLag) * kStride + 8 < kRing &&
                kBetterRefineWindow + kMaxPeriod + 4 < kRing,
              "the detector's reach");

inline float at(const Memory& m, int back)
{
    int i = m.write - back;
    if (i < 0)
        i += kRing;
    return m.ring[i] * (1.0f / 32768.0f);
}

inline float sample(const Memory& m, float back)
{
    float pos = static_cast<float>(m.write) - back;
    if (pos < 0.0f)
        pos += kRing;
    const int i = static_cast<int>(pos);
    const float f = pos - static_cast<float>(i);
    const int j = i + 1 >= kRing ? 0 : i + 1;
    return (m.ring[i] + f * static_cast<float>(m.ring[j] - m.ring[i])) * (1.0f / 32768.0f);
}

// sin(pi p)^2 for p in 0..1 (Bhaskara's sine; the grains still add up to a flat sum within 0.3%)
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

// YIN on the latest input: the period in samples, or 0 when nothing is pitched. Sloppy takes the
// deepest dip anywhere, so it jumps octaves.
float detect(Memory& m, bool sloppy, bool better)
{
    const int window = better ? kBetterWindow : kWindow;
    if (better)
    {
        for (int j = 0; j < kBetterWindow + kMaxLag; j++)
        {
            float sum = 0.0f;
            for (int k = 0; k < 8; k++)
                sum += at(m, 1 + j * kStride + k);
            m.low[j] = sum * 0.125f;
        }
    }
    auto point = [&m, better](int j) { return better ? m.low[j] : at(m, 1 + j * kStride); };

    float energy = 0.0f;
    for (int j = 0; j < window; j++)
    {
        const float v = point(j);
        energy += v * v;
    }
    if (energy < window * 1.0e-6f) // -60 dB: silence
        return 0.0f;

    float d[kMaxLag + 1];
    d[0] = 1.0f;
    float running = 0.0f;
    for (int lag = 1; lag <= kMaxLag; lag++)
    {
        float sum = 0.0f;
        for (int j = 0; j < window; j++)
        {
            const float diff = point(j) - point(j + lag);
            sum += diff * diff;
        }
        running += sum;
        d[lag] = running > 0.0f ? sum * lag / running : 1.0f; // cumulative mean normalised
    }

    int best = -1;
    if (!sloppy)
    {
        const float threshold = better ? 0.15f : 0.2f;
        for (int lag = kMinLag; lag <= kMaxLag; lag++)
        {
            if (d[lag] < threshold)
            {
                while (lag < kMaxLag && d[lag + 1] < d[lag])
                    lag++;
                best = lag;
                break;
            }
        }
    }
    if (best < 0)
    {
        int lowest = kMinLag;
        for (int lag = kMinLag + 1; lag <= kMaxLag; lag++)
        {
            if (d[lag] < d[lowest])
                lowest = lag;
        }
        if (d[lowest] < (sloppy ? 0.6f : 0.35f))
            best = lowest;
    }
    if (best < 0)
        return 0.0f;

    // at the full rate, a few samples either side, and between them
    const int centre = best * kStride;
    const int refine = better ? kBetterRefineWindow : kRefineWindow;
    float diffs[7];
    int lowest = 0;
    for (int k = 0; k < 7; k++)
    {
        const int lag = centre - 3 + k;
        float sum = 0.0f;
        for (int j = 0; j < refine; j++)
        {
            const float diff = at(m, 1 + j) - at(m, 1 + j + lag);
            sum += diff * diff;
        }
        diffs[k] = sum;
        if (sum < diffs[lowest])
            lowest = k;
    }
    float period = static_cast<float>(centre - 3 + lowest);
    if (lowest > 0 && lowest < 6)
    {
        const float a = diffs[lowest - 1], b = diffs[lowest], c = diffs[lowest + 1];
        const float den = a - 2.0f * b + c;
        if (den > 0.0f)
            period += 0.5f * (a - c) / den;
    }
    return period < kMinPeriod ? kMinPeriod : period > kMaxPeriod ? kMaxPeriod : period;
}

void spawn(Memory& m, float ratio, float formant, float sloppy)
{
    const bool voiced = m.voiced > 0.5f;
    const float period = voiced ? m.period : kUnvoicedPeriod;
    m.countdown += period / ratio * (1.0f + 0.3f * sloppy * random(m.seed));
    if (m.countdown < 1.0f)
        m.countdown = 1.0f;

    // A grain reads period samples either side of its mark; read faster than the input comes in, it
    // must start far enough back not to catch up with it.
    const float over = 1.0f - 2.0f / formant; // 0 or below while the formant is at most 2 (process clamps it)
    const float minBack = (over > 0.0f ? period * over : 0.0f) + 2.0f;
    if (voiced)
    {
        // the marks a period apart in the input, the latest that still fits
        while (m.markBack - period >= minBack)
            m.markBack -= period;
        if (m.markBack < minBack || m.markBack > minBack + period)
            m.markBack = minBack;
    }
    else
    {
        m.markBack = minBack;
    }

    Grain* g = &m.grain[0];
    for (Grain& candidate : m.grain)
    {
        if (candidate.step <= 0.0f)
        {
            g = &candidate;
            break;
        }
        if (candidate.phase > g->phase)
            g = &candidate; // all busy: the one nearest its end
    }
    g->back = m.markBack + period;
    g->phase = 0.0f;
    g->step = formant / (2.0f * period);
    g->rate = formant;
}
} // namespace

void process(void* memory, const Params& p, float* l, float* r, uint32_t n)
{
    Memory& m = *static_cast<Memory*>(memory);
    const float ratio = std::exp2(p.pitch / 12.0f);
    float formant = std::exp2(p.formant / 12.0f) * (p.lock ? ratio : 1.0f);
    formant = formant < 0.5f ? 0.5f : formant > 2.0f ? 2.0f : formant;
    // The grains' windows add up to ratio / formant: a smooth sound wants that divided out, a voice's
    // pulses (each in one grain) want it left; the root is between, within 1.5 dB of both an octave up.
    const float norm = std::sqrt(formant / ratio);
    if (m.period <= 0.0f)
        m.period = kUnvoicedPeriod;

    for (uint32_t i = 0; i < n; i++)
    {
        const float dryL = l[i], dryR = r != nullptr ? r[i] : dryL;
        float x = r != nullptr ? 0.5f * (dryL + dryR) : dryL;
        x = x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x;
        m.ring[m.write] = static_cast<int16_t>(x * 32767.0f);
        m.write = m.write + 1 >= kRing ? 0 : m.write + 1;
        m.markBack += 1.0f;

        m.countdown -= 1.0f;
        if (m.countdown <= 0.0f)
            spawn(m, ratio, formant, p.sloppy);

        float y = 0.0f;
        for (Grain& g : m.grain)
        {
            if (g.step <= 0.0f)
                continue;
            y += hann(g.phase) * sample(m, g.back);
            g.phase += g.step;
            g.back += 1.0f - g.rate;
            if (g.phase >= 1.0f)
                g.step = 0.0f;
        }
        y *= norm;
        l[i] = p.mix * y + (1.0f - p.mix) * dryL;
        if (r != nullptr)
            r[i] = p.mix * y + (1.0f - p.mix) * dryR;
    }

    if ((++m.blocks & 1u) == 0) // every other block (5.8 ms)
    {
        float period = detect(m, p.sloppy > 0.5f, p.better);
        if (p.better)
        {
            if (period > 0.0f)
            {
                // the median of this and the last two: a single wrong look is left out
                const float a = m.last[0] > 0.0f ? m.last[0] : period, b = m.last[1] > 0.0f ? m.last[1] : period;
                m.last[1] = m.last[0];
                m.last[0] = period;
                period = std::fmax(std::fmin(a, b), std::fmin(std::fmax(a, b), period));
                m.missed = 0;
            }
            else if (m.voiced > 0.5f && ++m.missed <= kBetterHold)
            {
                period = m.period; // a short gap: keep the pitch
            }
        }
        m.voiced = period > 0.0f ? 1.0f : 0.0f;
        if (period > 0.0f)
            m.period += (1.0f - 0.95f * p.sloppy) * (period - m.period);
    }
}

} // namespace shifter
