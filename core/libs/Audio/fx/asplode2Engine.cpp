#include "asplode2Engine.h"

#include <cmath>

// On the device the per-sample code runs from the fast instruction RAM (see asplodeEngine.cpp).
#if __has_include("config.h")
#include "config.h"
#endif
#ifdef AUDIO_CORE_RAM
#define ASPLODE2_HOT AUDIO_CORE_RAM
#else
#define ASPLODE2_HOT
#endif

namespace asplode2
{
namespace
{
inline int16_t toInt16(float v)
{
    return static_cast<int16_t>(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
}

// Positions are floats counted from the press; past this they are moved back, to keep them exact.
constexpr int kRebaseAt = kCapacity / 2;

inline float loopSamples(float volts)
{
    const float s = volts * (static_cast<float>(kCapacity) / 10.0f);
    return s < Engine::kMinLoop ? Engine::kMinLoop : s > Engine::kMaxLoop ? Engine::kMaxLoop : s;
}
} // namespace

void Engine::init(int16_t* ringL, int16_t* ringR)
{
    ring[0] = ringL;
    ring[1] = ringR;
    reset();
}

void Engine::reset()
{
    origin = 0;
    recorded = 0;
    env = 0.0f;
    next = 0.0f;
    ch[0] = ch[1] = Channel{ 0.0f, 0.0f, 0.0f };
    gate = false;
    playing = false;
}

// Channel c at position p (clamped to what has been recorded), in int16 units.
ASPLODE2_HOT float Engine::interp(int c, float p) const
{
    const int last = recorded - 1;
    int i = static_cast<int>(p);
    float f = p - static_cast<float>(i);
    if (i >= last)
    {
        i = last;
        f = 0.0f;
    }
    if (i < 0)
    {
        i = 0;
        f = 0.0f;
    }
    int idx = origin + i;
    while (idx >= kCapacity)
        idx -= kCapacity;
    const float a = ring[c][idx];
    if (f == 0.0f)
        return a;
    if (++idx == kCapacity)
        idx = 0;
    return a + f * (ring[c][idx] - a);
}

ASPLODE2_HOT float Engine::render(int c, float len, bool reverse, float speed, float xfade)
{
    Channel& k = ch[c];
    const float end = k.start + k.len; // this pass's end; it may not be recorded yet
    const float live = static_cast<float>(recorded - 1);
    float y = interp(c, k.pos);

    // crossfade across the seam being approached, into where the next pass starts
    const float xl = xfade < 0.5f * k.len ? xfade : 0.5f * k.len;
    if (xl >= 1.0f)
    {
        if (!reverse)
        {
            const float d = end - k.pos;
            if (d < xl)
            {
                const float w = 1.0f - d / xl;
                y = y * std::sqrt(1.0f - w) + interp(c, next + (xl - d)) * std::sqrt(w);
            }
        }
        else
        {
            const float d = k.pos - k.start;
            const float top = (next + len < live ? next + len : live);
            if (d < xl && top - next > xl)
            {
                const float w = 1.0f - d / xl;
                y = y * std::sqrt(1.0f - w) + interp(c, top - (xl - d)) * std::sqrt(w);
            }
        }
    }

    if (!reverse)
    {
        k.pos += speed;
        // the end, or (pitched up past the input, or no longer recording) the newest sample
        const float limit = gate ? live + 1.0f : live;
        if (k.pos >= end || k.pos > limit)
        {
            const float over = k.pos >= end ? k.pos - end : 0.0f;
            k.start = next;
            k.len = len;
            k.pos = next + over;
        }
    }
    else
    {
        k.pos -= speed;
        if (k.pos < k.start)
        {
            const float under = k.start - k.pos;
            k.start = next;
            k.len = len;
            const float top = (next + len < live ? next + len : live);
            k.pos = top - under > next ? top - under : next;
        }
    }
    return y;
}

// Moves every position back by kRebaseAt, so the floats stay small however long it is held.
void Engine::rebase()
{
    origin += kRebaseAt;
    if (origin >= kCapacity)
        origin -= kCapacity;
    recorded -= kRebaseAt;
    next -= kRebaseAt;
    for (auto& k : ch)
    {
        k.pos -= kRebaseAt;
        k.start -= kRebaseAt;
    }
}

ASPLODE2_HOT bool Engine::process(float* l, float* r, int n, bool pressed, const Params& p)
{
    if (pressed != gate)
    {
        gate = pressed;
        if (pressed)
        {
            // the loop starts now
            origin = 0;
            recorded = 0;
            env = 0.0f;
            next = 0.0f;
            ch[0] = ch[1] = Channel{ 0.0f, 0.0f, 0.0f };
            ch[0].len = loopSamples(p.length);
            ch[1].len = loopSamples(p.length + p.spread);
            playing = ring[0] != nullptr;
        }
        // released: it keeps looping while the caller fades it out
    }
    if (!playing)
        return false;

    const bool reverse = p.pitch < 0.0f;
    const float speed = std::exp2(std::fabs(p.pitch) - 5.0f);
    const float attackSamples = std::exp2(p.time - 10.0f) * kSampleRate;
    const float envStep = p.level / (attackSamples > 1.0f ? attackSamples : 1.0f);
    const float drift = p.drift < 0.0f ? 0.0f : p.drift > 1.0f ? 1.0f : p.drift;
    constexpr float kToFloat = 1.0f / 32768.0f;

    for (int i = 0; i < n; i++)
    {
        // record from the press on, while the ring has room in front of the oldest start
        float oldest = next < ch[0].start ? next : ch[0].start;
        oldest = ch[1].start < oldest ? ch[1].start : oldest;
        if (gate && recorded - static_cast<int>(oldest) < kCapacity - 2)
        {
            int idx = origin + recorded;
            while (idx >= kCapacity)
                idx -= kCapacity;
            ring[0][idx] = toInt16(l[i] * 32768.0f);
            ring[1][idx] = toInt16(r[i] * 32768.0f);
            recorded++;
        }

        if (gate)
        {
            env += envStep;
            if (env > p.level)
                env = p.level;
            // the start drifts forward, never past the newest sample
            const float live = static_cast<float>(recorded - 1);
            next += drift;
            if (next > live)
                next = live;
        }

        const float lenL = loopSamples(p.length + env);
        const float lenR = loopSamples(p.length + env + p.spread);
        l[i] = render(0, lenL, reverse, speed, p.xfade) * kToFloat;
        r[i] = render(1, lenR, reverse, speed, p.xfade) * kToFloat;

        if (next >= static_cast<float>(kRebaseAt) + 1.0f && ch[0].start >= kRebaseAt && ch[1].start >= kRebaseAt)
            rebase();
    }
    return true;
}

} // namespace asplode2
