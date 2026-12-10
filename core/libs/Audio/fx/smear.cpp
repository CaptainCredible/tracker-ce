#include "smear.h"

#include <cmath>

#include "fft.h"
#include "fftTables.h"

namespace smear
{
namespace
{
constexpr float kFs = 44117.64706f; // AUDIO_SAMPLE_RATE_EXACT
constexpr int kN = fft::kSize, kHop = kN / 4, kBins = fft::kBins;
constexpr float kBinHz = kFs / kN;

struct Memory
{
    float in[kN];     // the latest input
    float out[kN];    // the overlap-added output; out[0..kHop) plays next
    float work[kN];   // the frame being transformed
    float level[kBins]; // each bin's smoothed level
    int32_t pos;      // samples into the hop
    uint32_t seed;
};
static_assert(sizeof(Memory) <= kMemoryBytes, "Smear fits the slot's delay line");

// The periodic Hann window from the FFT's table: in and out at 4x overlap it adds up to exactly 1.5.
inline float hann(int i)
{
    const float c = i < fft::kTableSize ? fft::kCos[i] : -fft::kCos[i - fft::kTableSize];
    return 0.5f - 0.5f * c;
}

// log2 to about 0.005 (0.03 dB), and its inverse to about 0.1%: enough for rounding levels
inline float fastLog2(float x)
{
    union
    {
        float f;
        uint32_t i;
    } u = { x };
    const float y = static_cast<float>(static_cast<int>((u.i >> 23) & 255) - 128);
    u.i = (u.i & 0x007FFFFF) | 0x3F800000;
    return y + (-0.34484843f * u.f + 2.02466578f) * u.f - 0.65871759f;
}
inline float fastExp2(float x)
{
    x = x < -126.0f ? -126.0f : x > 126.0f ? 126.0f : x;
    const float fl = std::floor(x), f = x - fl;
    union
    {
        uint32_t i;
        float f;
    } u = { static_cast<uint32_t>(static_cast<int>(fl) + 127) << 23 };
    return u.f * (1.0f + f * (0.6960656f + f * (0.2244635f + f * 0.0794402f)));
}

inline uint32_t next(uint32_t& seed)
{
    seed = seed * 1664525u + 1013904223u;
    return seed;
}

void frame(Memory& m, const Params& p)
{
    float* w = m.work;
    for (int i = 0; i < kN; i++)
        w[i] = m.in[i] * hann(i);
    fft::forward(w);

    const int lo = static_cast<int>(p.low / kBinHz), hi = static_cast<int>(p.high / kBinHz + 1.0f);
    // QUALITY: bands of bins, level steps, a floor below the loudest, and the top cut, all growing
    const float q = p.quality;
    const int group = 1 + static_cast<int>(q * q * 15.0f + 0.5f);
    const float step = 9.0f * q / 6.0206f; // in log2 units (doublings)
    const float floorDb = 96.0f - 76.0f * q;
    const int cut = static_cast<int>((20000.0f - 15000.0f * q * q) / kBinHz);
    const float follow = 1.0f - 0.995f * p.smear * (2.0f - p.smear); // per hop

    // levels: smoothed over time, then grouped
    float loudest = 0.0f;
    auto re = [w](int k) -> float& { return k == 0 ? w[0] : k == kBins - 1 ? w[1] : w[2 * k]; };
    for (int k = 0; k < kBins; k++)
    {
        const float r = re(k), i = (k == 0 || k == kBins - 1) ? 0.0f : w[2 * k + 1];
        const float mag = std::sqrt(r * r + i * i);
        m.level[k] += follow * (mag - m.level[k]);
        loudest = std::fmax(loudest, m.level[k]);
    }
    const float floorLevel = loudest * std::exp2(-floorDb / 6.0206f);

    for (int k0 = 0; k0 < kBins; k0 += group)
    {
        const int k1 = k0 + group < kBins ? k0 + group : kBins;
        float sum = 0.0f; // a band shares its power: a loud bin spread over it, not watered down
        for (int k = k0; k < k1; k++)
            sum += m.level[k] * m.level[k];
        float level = std::sqrt(sum / (k1 - k0));
        if (step > 0.01f && level > 1.0e-20f)
            level = fastExp2(std::round(fastLog2(level) / step) * step);
        for (int k = k0; k < k1; k++)
        {
            if (k < lo || k > hi)
                continue; // outside LOW..HIGH: as it came
            float& rr = re(k);
            float* ii = (k == 0 || k == kBins - 1) ? nullptr : &w[2 * k + 1];
            const float r = rr, i = ii ? *ii : 0.0f;
            const float mag = std::sqrt(r * r + i * i);
            float target = (level < floorLevel || k > cut) ? 0.0f : level;
            float cr = mag > 1.0e-12f ? r / mag : 1.0f, ci = mag > 1.0e-12f ? i / mag : 0.0f;
            if (p.diffuse > 0.0f && ii)
            {
                // turn the phase by up to half a turn either way
                const uint32_t h = next(m.seed);
                const int idx = static_cast<int>((h >> 8) % fft::kTableSize * p.diffuse);
                const float c = fft::kCos[idx], s = (h & 1u) ? fft::kSin[idx] : -fft::kSin[idx];
                const float nr = cr * c - ci * s;
                ci = cr * s + ci * c;
                cr = nr;
            }
            rr = cr * target;
            if (ii)
                *ii = ci * target;
        }
    }

    fft::inverse(w);
    // Hann in and out at 4x overlap add up to 1.5
    for (int i = 0; i < kN; i++)
        m.out[i] += w[i] * hann(i) * (1.0f / 1.5f);
}
} // namespace

void process(void* memory, const Params& p, float* l, float* r, uint32_t n)
{
    Memory& m = *static_cast<Memory*>(memory);
    for (uint32_t i = 0; i < n; i++)
    {
        const float dryL = l[i], dryR = r != nullptr ? r[i] : dryL;
        m.in[kN - kHop + m.pos] = r != nullptr ? 0.5f * (dryL + dryR) : dryL;
        const float y = m.out[m.pos];
        l[i] = p.mix * y + (1.0f - p.mix) * dryL;
        if (r != nullptr)
            r[i] = p.mix * y + (1.0f - p.mix) * dryR;
        if (++m.pos == kHop)
        {
            m.pos = 0;
            for (int k = 0; k < kN - kHop; k++)
                m.out[k] = m.out[k + kHop];
            for (int k = kN - kHop; k < kN; k++)
                m.out[k] = 0.0f;
            frame(m, p);
            for (int k = 0; k < kN - kHop; k++)
                m.in[k] = m.in[k + kHop];
        }
    }
}

} // namespace smear
