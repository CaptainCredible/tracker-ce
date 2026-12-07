#include "fadeToGrey.h"

#include <cmath>
#include <cstring>

#if __has_include("config.h")
#include "config.h"
#endif
#ifdef AUDIO_CORE_RAM
#define FADETOGREY_HOT AUDIO_CORE_RAM
#else
#define FADETOGREY_HOT
#endif

namespace fadetogrey
{
namespace
{
constexpr float kPi = 3.14159265f;
constexpr float kMaxFeedback = 0.92f;

inline int16_t toInt16(float v)
{
    v *= 32768.0f;
    return static_cast<int16_t>(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
}

// A soft limit in the feedback path, so a full wash saturates instead of running away.
inline float soft(float x)
{
    return x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x * (1.5f - 0.5f * x * x);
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
    writeIdx = 0;
    delay = 0.0f;
    amount = 0.0f;
    dark[0] = dark[1] = 0.0f;
    std::memset(&hp, 0, sizeof(hp));
    std::memset(&lp, 0, sizeof(lp));
    hp.b0 = lp.b0 = 1.0f;
    written = 0;
}

// RBJ cookbook, Q 0.707.
void Engine::design(Biquad& q, float hz, bool highPass)
{
    const float w = 2.0f * kPi * hz / kSampleRate;
    const float c = std::cos(w), alpha = std::sin(w) * 0.70711f;
    const float a0 = 1.0f + alpha;
    if (highPass)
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
    q.a2 = (1.0f - alpha) / a0;
}

FADETOGREY_HOT void Engine::process(float* l, float* r, int n, const Params& p)
{
    if (ring[0] == nullptr)
        return;

    const float target = p.amount < 0.0f ? 0.0f : p.amount > 1.0f ? 1.0f : p.amount;
    const float x = target * p.narrow;
    design(hp, 20.0f * std::exp2(x * 5.644f), true);        // 20 Hz .. 1 kHz
    design(lp, 20000.0f * std::exp2(-x * 4.059f), false);   // 20 kHz .. 1.2 kHz
    const float darkCoef = 1.0f - std::exp(-2.0f * kPi * (20000.0f * std::exp2(-x * 4.059f)) / kSampleRate);

    float wantDelay = p.delaySamples;
    wantDelay = wantDelay < 64.0f ? 64.0f : wantDelay > kCapacity - 4 ? kCapacity - 4 : wantDelay;
    if (delay <= 0.0f)
        delay = wantDelay;

    const float step = (target - amount) / static_cast<float>(n);
    for (int i = 0; i < n; i++)
    {
        amount += step;
        const float a = amount;
        const float fb = a * p.feedback * kMaxFeedback;
        const float send = a;
        const float direct = 1.0f - a * p.fade;

        delay += (wantDelay - delay) * 0.0005f; // a tempo change glides
        float rp = static_cast<float>(writeIdx) - delay;
        if (rp < 0.0f)
            rp += kCapacity;
        int i0 = static_cast<int>(rp);
        const float f = rp - static_cast<float>(i0);
        int i1 = i0 + 1;
        if (i1 >= kCapacity)
            i1 = 0;
        constexpr float kToFloat = 1.0f / 32768.0f;
        float echoL = 0.0f, echoR = 0.0f;
        if (written > delay + 1.0f) // only what was written since the reset
        {
            echoL = (ring[0][i0] + f * (ring[0][i1] - ring[0][i0])) * kToFloat;
            echoR = (ring[1][i0] + f * (ring[1][i1] - ring[1][i0])) * kToFloat;
        }

        const float inL = lp.run(0, hp.run(0, l[i]));
        const float inR = lp.run(1, hp.run(1, r[i]));

        // ping-pong: the input goes in on the left, each side feeds the other
        dark[0] += darkCoef * (echoR - dark[0]);
        dark[1] += darkCoef * (echoL - dark[1]);
        ring[0][writeIdx] = toInt16(soft(0.5f * (inL + inR) * send + dark[0] * fb));
        ring[1][writeIdx] = toInt16(soft(dark[1] * fb));
        if (++writeIdx == kCapacity)
            writeIdx = 0;
        if (written < kCapacity)
            written++;

        l[i] = inL * direct + echoL * a;
        r[i] = inR * direct + echoR * a;
    }
    amount = target;
}

} // namespace fadetogrey
