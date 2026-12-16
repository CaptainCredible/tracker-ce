#ifndef LIBS_AUDIO_FX_LFO_H_
#define LIBS_AUDIO_FX_LFO_H_

// CE-CC: the LFO the punch-in slots and the insert slots modulate a parameter with, and the Inserts
// page's scope draws. -1..1; a cycle at hz(rate) (0.05..50 Hz; 0..127 was 0.05..20 Hz before 1.1.91
// and still is, the curve goes on to 147). Random takes a new value each cycle;
// meander glides (an S-curve) from the last random value to the next, so it keeps its full depth at
// any rate (a smoothed random would lose it at the fast end). Plain data, no dependencies.

#include <cmath>
#include <cstdint>

namespace lfo
{

enum Shape : uint8_t
{
    kSine,
    kTriangle,
    kSquare,
    kSaw, // down, as a filter's wah usually goes
    kRandom,
    kMeander,
    kShapeCount
};

constexpr int kRateMax = 147; // 127 = 20 Hz (the old top), 147 = 50 Hz

inline float hz(int rate)
{
    rate = rate < 0 ? 0 : rate > kRateMax ? kRateMax : rate;
    const float h = 0.05f * std::exp2(rate / 127.0f * 8.6439f); // 0.05..20 Hz at 127, on to 50
    return h < 50.0f ? h : 50.0f;
}

// -1..1 from a 32-bit state.
inline float random(uint32_t& seed)
{
    seed = seed * 1664525u + 1013904223u;
    return static_cast<int32_t>(seed) * (1.0f / 2147483648.0f);
}

struct Run
{
    float phase; // 0..1
    float from;  // the meander's start this cycle
    float to;    // random's value, the meander's goal
};

// From the start of a cycle; the meander sets off from 0 (the parameter as set).
inline void restart(Run& run, uint32_t& seed)
{
    run.phase = 0.0f;
    run.from = 0.0f;
    run.to = random(seed);
}

inline float value(const Run& run, int shape)
{
    const float ph = run.phase;
    switch (shape)
    {
        case kTriangle: return ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph;
        case kSquare: return ph < 0.5f ? 1.0f : -1.0f;
        case kSaw: return 1.0f - 2.0f * ph;
        case kRandom: return run.to;
        case kMeander: return run.from + (run.to - run.from) * (0.5f - 0.5f * std::cos(3.1415927f * ph));
        default: return std::sin(6.2831853f * ph);
    }
}

// Moves the phase on by cycles (below 1); a new cycle takes a new random value.
inline void advance(Run& run, float cycles, uint32_t& seed)
{
    run.phase += cycles;
    if (run.phase >= 1.0f)
    {
        run.phase -= std::floor(run.phase);
        run.from = run.to;
        run.to = random(seed);
    }
}

} // namespace lfo

#endif // LIBS_AUDIO_FX_LFO_H_
