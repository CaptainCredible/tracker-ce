#include "asplodeEngine.h"

#include <cmath>

// On the device the per-sample code runs from the fast instruction RAM like the rest of the audio.
// (Not in the header: GCC refuses that section on inline functions.)
#if __has_include("config.h")
#include "config.h"
#endif
#ifdef AUDIO_CORE_RAM
#define ASPLODE_HOT AUDIO_CORE_RAM
#else
#define ASPLODE_HOT
#endif

namespace asplode
{

ASPLODE_HOT bool Engine::process(const int16_t* inL, const int16_t* inR, int16_t* outL, int16_t* outR, int n, bool pressed, float wet, const Params& p)
{
    if (pressed != gate)
    {
        if (pressed)
            onPress();
        else
            onRelease();
        gate = pressed;
    }

    // the fast path: idle and fully dry, so only record
    if (!gate && mix == 0.0f)
    {
        record(inL, inR, n);
        return false;
    }

    const float target = (gate && playing) ? wet : 0.0f;
    const bool reverse = p.pitch < 0.0f;
    const float speed = std::exp2(std::fabs(p.pitch) - 5.0f);
    const float attackSec = std::exp2(p.time - 10.0f);
    const float attackSamples = attackSec * kSampleRate;
    const float envStep = p.level / (attackSamples > 1.0f ? attackSamples : 1.0f);
    const float xfade = p.xfade;

    bool any = false;
    for (int i = 0; i < n; i++)
    {
        const float dryL = inL ? inL[i] : 0.0f;
        const float dryR = inR ? inR[i] : 0.0f;
        if (!gate)
            recordOne(inL ? inL[i] : 0, inR ? inR[i] : 0);

        // envelope: rises to Level while pressed, 0 otherwise (Release 0)
        if (gate)
        {
            env += envStep;
            if (env > p.level)
                env = p.level;
        }
        else
        {
            env = 0.0f;
        }
        const float startL = clamp10(p.start - env);
        const float startR = clamp10(startL - p.spread);

        float wetL = 0.0f, wetR = 0.0f;
        if (playing)
        {
            wetL = render(ch[0], startL, reverse, speed, xfade);
            wetR = render(ch[1], startR, reverse, speed, xfade);
        }

        mix += kMixCoef * (target - mix);

        const float half = 0.5f * mix;
        const int16_t oL = toInt16(half * (wetL - dryL));
        const int16_t oR = toInt16(half * (wetR - dryR));
        outL[i] = oL;
        outR[i] = oR;
        any = any || oL != 0 || oR != 0;
    }
    if (!gate && mix < 1.0e-4f)
        mix = 0.0f;
    return any;
}

ASPLODE_HOT void Engine::recordOne(int16_t l, int16_t r)
{
    ch[0].ring[write] = l;
    ch[1].ring[write] = r;
    if (++write == kCapacity)
        write = 0;
    if (count < kCapacity)
        count++;
}

ASPLODE_HOT void Engine::record(const int16_t* inL, const int16_t* inR, int n)
{
    for (int i = 0; i < n; i++)
        recordOne(inL ? inL[i] : 0, inR ? inR[i] : 0);
}

void Engine::onPress()
{
    len = count;
    playing = len >= 64;
    if (!playing)
        return;
    base = write - len;
    if (base < 0)
        base += kCapacity;
    end = static_cast<float>(len);
    for (auto& c : ch)
        c.needStart = true;
}

void Engine::onRelease()
{
    playing = false; // recording starts again from empty
    count = 0;
}

ASPLODE_HOT float Engine::at(const Channel& c, int i) const
{
    i = i < 0 ? 0 : i > len - 1 ? len - 1 : i;
    int idx = base + i;
    if (idx >= kCapacity)
        idx -= kCapacity;
    return c.ring[idx];
}

ASPLODE_HOT float Engine::interp(const Channel& c, float p) const
{
    const int i = static_cast<int>(std::floor(p));
    const float f = p - static_cast<float>(i);
    return at(c, i) * (1.0f - f) + at(c, i + 1) * f;
}

ASPLODE_HOT float Engine::snap(const Channel& c, float p) const
{
    const int centre = static_cast<int>(std::lround(p));
    for (int d = 0; d <= kMaxSnap; d++)
    {
        for (int k = 0; k < 2; k++)
        {
            const int s = k == 0 ? centre + d : centre - d;
            if (s > 0 && s < len && at(c, s - 1) <= 0.0f && at(c, s) > 0.0f)
                return static_cast<float>(s);
        }
    }
    return p;
}

ASPLODE_HOT float Engine::pickStart(const Channel& c, float startV) const
{
    float s = startV / 10.0f * static_cast<float>(len);
    if (s > end - kMinLoop)
        s = end - kMinLoop; // the prototype's minimum loop, before the snap
    const float snapped = snap(c, s);
    return snapped > 0.0f ? snapped : 0.0f;
}

ASPLODE_HOT float Engine::render(Channel& c, float startV, bool reverse, float speed, float xfade)
{
    if (c.needStart)
    {
        c.start = pickStart(c, startV);
        c.pos = reverse ? end - 1.0f : c.start;
        c.needStart = false;
    }
    float y = interp(c, c.pos);
    // crossfade across the seam being approached
    const float half = 0.5f * (end - c.start);
    const float xl = xfade < half ? xfade : half;
    if (xl >= 1.0f)
    {
        const float d = reverse ? (c.pos - c.start) : (end - c.pos);
        if (d < xl)
        {
            const float w = 1.0f - d / xl;
            const float partner = reverse ? end - (xl - d) : c.start + (xl - d);
            y = y * std::sqrt(1.0f - w) + interp(c, partner) * std::sqrt(w);
        }
    }
    c.pos += reverse ? -speed : speed;
    if (!reverse && c.pos >= end)
    {
        c.start = pickStart(c, startV);
        c.pos = c.start + (c.pos - end);
    }
    if (reverse && c.pos < c.start)
    {
        c.start = pickStart(c, startV); // as the prototype: from the new start
        c.pos = end - (c.start - c.pos);
    }
    const float last = static_cast<float>(len) - 1.0f;
    c.pos = c.pos < 0.0f ? 0.0f : c.pos > last ? last : c.pos;
    return y;
}

} // namespace asplode
